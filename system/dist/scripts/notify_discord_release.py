#!/usr/bin/env python3
"""Announce a published HibiscusXR GitLab release to Discord exactly once under normal CI retries.

Delivery state is persisted in the project's Generic Package Registry using CI_JOB_TOKEN.
The release jobs share resource_group=os-release so simultaneous retry jobs do not race.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

DEFAULT_ROLE_ID = "1585308177539530802"
MAX_EMBED_DESCRIPTION = 3900
STATE_PACKAGE = "hbxr-discord-announcements"
STATE_VERSION = "v1"


def build_webhook_url(url: str) -> str:
    parts = urllib.parse.urlsplit(url.strip())
    if parts.scheme != "https" or parts.hostname not in {"discord.com", "discordapp.com"}:
        raise ValueError("DISCORD_RELEASE_WEBHOOK_URL must be an HTTPS Discord webhook URL")
    if not parts.path.startswith("/api/webhooks/"):
        raise ValueError("DISCORD_RELEASE_WEBHOOK_URL does not look like a Discord webhook URL")
    query = urllib.parse.parse_qsl(parts.query, keep_blank_values=True)
    if not any(key == "wait" for key, _ in query):
        query.append(("wait", "true"))
    return urllib.parse.urlunsplit((parts.scheme, parts.netloc, parts.path, urllib.parse.urlencode(query), parts.fragment))


def truncate_notes(notes: str, release_url: str) -> str:
    notes = notes.strip()
    if not notes:
        return f"Release successfully published. [View release notes and downloads]({release_url})"
    if len(notes) <= MAX_EMBED_DESCRIPTION:
        return notes
    suffix = f"\n\n[… release notes truncated]({release_url})"
    return notes[: MAX_EMBED_DESCRIPTION - len(suffix)].rstrip() + suffix


def make_payload(*, tag: str, name: str, release_url: str, notes: str, role_id: str) -> dict:
    if not role_id.isdigit():
        raise ValueError("DISCORD_RELEASE_ROLE_ID must contain a numeric Discord role ID")
    title = name.strip()[:256] or f"HibiscusXR {tag}"
    description = truncate_notes(notes, release_url)
    return {
        "username": "HBXR Releases",
        "content": f"<@&{role_id}>",
        "embeds": [{
            "title": title,
            "url": release_url,
            "description": description,
            "color": 0x3BA55D,
            "fields": [
                {"name": "Version", "value": f"`{tag}`", "inline": True},
                {"name": "Downloads", "value": f"[Open official GitLab release]({release_url})", "inline": True},
            ],
            "footer": {"text": "HibiscusXR · Official GitLab release"},
        }],
        "allowed_mentions": {"parse": [], "roles": [role_id], "users": [], "replied_user": False},
    }


def _gitlab_context() -> tuple[str, str, str]:
    api = os.getenv("CI_API_V4_URL", "").rstrip("/")
    project_id = os.getenv("CI_PROJECT_ID", "").strip()
    token = os.getenv("CI_JOB_TOKEN", "").strip()
    if not api or not project_id.isdigit() or not token:
        raise RuntimeError("GitLab CI_API_V4_URL, CI_PROJECT_ID and CI_JOB_TOKEN are required for duplicate protection")
    return api, project_id, token


def _read_gitlab_json(url: str, token: str) -> tuple[object, str]:
    request = urllib.request.Request(url, headers={"JOB-TOKEN": token}, method="GET")
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            data = json.loads(response.read().decode("utf-8"))
            next_page = response.headers.get("X-Next-Page", "").strip()
            return data, next_page
    except urllib.error.HTTPError as exc:
        raise RuntimeError(f"GitLab announcement-state lookup failed (HTTP {exc.code})") from exc
    except urllib.error.URLError as exc:
        raise RuntimeError(f"Could not check GitLab announcement state: {exc.reason}") from exc
    except json.JSONDecodeError as exc:
        raise RuntimeError("GitLab returned invalid JSON while checking announcement state") from exc


def announcement_exists(tag: str) -> bool:
    # Use the Packages API rather than downloading the marker file. This avoids
    # redirecting a CI_JOB_TOKEN to object storage on installations that use it.
    api, project_id, token = _gitlab_context()
    package_query = urllib.parse.urlencode({
        "package_type": "generic",
        "package_name": STATE_PACKAGE,
        "package_version": STATE_VERSION,
        "per_page": 100,
        "page": 1,
    })
    packages_url = f"{api}/projects/{project_id}/packages?{package_query}"
    package_ids: list[int] = []
    while packages_url:
        data, next_page = _read_gitlab_json(packages_url, token)
        if not isinstance(data, list):
            raise RuntimeError("GitLab package list response was not an array")
        for item in data:
            if (isinstance(item, dict)
                    and item.get("name") == STATE_PACKAGE
                    and item.get("version") == STATE_VERSION
                    and item.get("package_type") == "generic"
                    and isinstance(item.get("id"), int)):
                package_ids.append(item["id"])
        if next_page:
            parsed = urllib.parse.urlsplit(packages_url)
            query = dict(urllib.parse.parse_qsl(parsed.query))
            query["page"] = next_page
            packages_url = urllib.parse.urlunsplit((parsed.scheme, parsed.netloc, parsed.path, urllib.parse.urlencode(query), ""))
        else:
            packages_url = ""

    marker_name = f"{tag}.json"
    for package_id in package_ids:
        files_query = urllib.parse.urlencode({"per_page": 100, "page": 1})
        files_url = f"{api}/projects/{project_id}/packages/{package_id}/package_files?{files_query}"
        while files_url:
            data, next_page = _read_gitlab_json(files_url, token)
            if not isinstance(data, list):
                raise RuntimeError("GitLab package-file response was not an array")
            if any(isinstance(item, dict) and item.get("file_name") == marker_name for item in data):
                return True
            if next_page:
                parsed = urllib.parse.urlsplit(files_url)
                query = dict(urllib.parse.parse_qsl(parsed.query))
                query["page"] = next_page
                files_url = urllib.parse.urlunsplit((parsed.scheme, parsed.netloc, parsed.path, urllib.parse.urlencode(query), ""))
            else:
                files_url = ""
    return False


def save_announcement_state(tag: str, release_url: str) -> None:
    api, project_id, token = _gitlab_context()
    filename = urllib.parse.quote(f"{tag}.json", safe="-_.")
    url = f"{api}/projects/{project_id}/packages/generic/{STATE_PACKAGE}/{STATE_VERSION}/{filename}"
    body = json.dumps({"tag": tag, "release_url": release_url, "announced": True}).encode("utf-8")
    request = urllib.request.Request(
        url,
        data=body,
        headers={"JOB-TOKEN": token, "Content-Type": "application/json"},
        method="PUT",
    )
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            if response.status not in (200, 201):
                raise RuntimeError(f"GitLab returned unexpected state-upload status {response.status}")
    except urllib.error.HTTPError as exc:
        raise RuntimeError(f"Discord accepted the message, but GitLab could not save duplicate-protection state (HTTP {exc.code})") from exc
    except urllib.error.URLError as exc:
        raise RuntimeError(f"Discord accepted the message, but GitLab state persistence failed: {exc.reason}") from exc


def post_payload(url: str, payload: dict, timeout: int = 20) -> None:
    data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    request = urllib.request.Request(
        url,
        data=data,
        headers={"Content-Type": "application/json", "User-Agent": "HibiscusXR-GitLab-Release-Notifier/1.1"},
        method="POST",
    )
    last_error: Exception | None = None
    for attempt in range(4):
        try:
            with urllib.request.urlopen(request, timeout=timeout) as response:
                if response.status not in (200, 201, 204):
                    raise RuntimeError(f"Discord returned unexpected HTTP status {response.status}")
                return
        except urllib.error.HTTPError as exc:
            body = exc.read().decode("utf-8", errors="replace")[:500]
            if exc.code == 429 or 500 <= exc.code < 600:
                last_error = RuntimeError(f"Discord returned HTTP {exc.code}: {body}")
                if attempt < 3:
                    retry_after = exc.headers.get("Retry-After", "")
                    try:
                        delay = min(max(float(retry_after), 1.0), 15.0) if retry_after else 2 ** attempt
                    except ValueError:
                        delay = 2 ** attempt
                    time.sleep(delay)
                    continue
            raise RuntimeError(f"Discord webhook rejected the release announcement (HTTP {exc.code}): {body}") from exc
        except urllib.error.URLError as exc:
            last_error = RuntimeError(f"Could not reach Discord webhook: {exc.reason}")
            if attempt < 3:
                time.sleep(2 ** attempt)
                continue
    raise last_error or RuntimeError("Discord webhook delivery failed")


def announce_once(*, tag: str, webhook: str, payload: dict, release_url: str) -> bool:
    if announcement_exists(tag):
        print(f"Discord announcement already recorded for {tag}; skipping duplicate.")
        return False
    post_payload(build_webhook_url(webhook), payload)
    save_announcement_state(tag, release_url)
    print(f"Discord announcement sent and recorded for {tag}.")
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--release-url", required=True)
    parser.add_argument("--notes-file", type=Path, required=True)
    parser.add_argument("--role-id", default=os.getenv("DISCORD_RELEASE_ROLE_ID", DEFAULT_ROLE_ID))
    args = parser.parse_args()

    webhook = os.getenv("DISCORD_RELEASE_WEBHOOK_URL", "").strip()
    if not webhook:
        raise RuntimeError("DISCORD_RELEASE_WEBHOOK_URL is not available in this release job")
    notes = args.notes_file.read_text(encoding="utf-8")
    payload = make_payload(
        tag=args.tag,
        name=args.name,
        release_url=args.release_url,
        notes=notes,
        role_id=args.role_id.strip(),
    )
    announce_once(tag=args.tag, webhook=webhook, payload=payload, release_url=args.release_url)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        # Never print the webhook URL or request headers.
        print(f"Discord announcement error: {exc}", file=sys.stderr)
        raise SystemExit(1)
