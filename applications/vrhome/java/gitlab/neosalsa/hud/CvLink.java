package gitlab.neosalsa.hud;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;
import android.os.PowerManager;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import android.system.StructStatVfs;
import android.util.Log;

import java.util.ArrayList;
import java.util.List;

/*
 * Controller link over the image's CV controller service: two tracked
 * slots polled for link state, BLE mac, serial, charge and battery over
 * raw binder transactions (the service ships no client library, so the
 * codes are spelled out); link scan and unbind are fire-and-forget, and
 * poke() is the broadcast trio that wakes the service's SPI/sensor
 * threads when the shared-memory feed goes quiet.
 *
 * This file is the device layer for the link: every package name,
 * action and transaction code in here belongs to that one service, and
 * probe() only instantiates it when resolveService says the service
 * exists on the image - the rest of the shell never names it.
 */
final class CvLink implements CtrlService {
    private static final String TAG = "vrhud.cvlink";
    private static final String PKG =
            "com.picovr.picovrlib.cvcontroller";
    private static final String ACTION =
            "com.picovr.picovrlib.cvcontrollerlib.CVControllerAIDLService";
    private static final String IFACE =
            "com.picovr.picovrlib.cvcontrollerlib.CVControllerAIDLService";
    private static final String CB_IFACE =
            "com.picovr.picovrlib.cvcontrollerlib.ICVAIDLServiceCallback";
    private static final int TR_KEY_EVENT = 2, TR_START_THREAD = 7,
            TR_STOP_THREAD = 8, TR_REGISTER_CB = 12, TR_CTRL_SN = 18,
            TR_UNBIND = 19,
            TR_INTERRUPT_PAIR = 28, TR_DEV_BLE_MAC = 39,
            TR_USB_PAIR = 43, TR_CV2_CONN = 45, TR_START_PAIR = 50,
            TR_STOP_PAIR = 51, TR_SET_UNITY = 54, TR_CHARGING = 62,
            TR_SET_ALL_CHANNEL = 71;
    private static final int CH_LEFT = 0x01, CH_RIGHT = 0x02;
    private static final String NDI_DIR = "/persist/ndi";
    private static final String CH_LEFT_FILE = "/persist/ndi/left";
    private static final String CH_RIGHT_FILE = "/persist/ndi/right";
    private static final String SELINUX_ENFORCE = "/sys/fs/selinux/enforce";
    private static final int PROVISION_MAX_ATTEMPTS = 3;
    private static final long PROVISION_RETRY_MS = 500;
    private static final int CH_MISSING = 0, CH_REGULAR = 1,
            CH_INACCESSIBLE = 2, CH_NOT_REGULAR = 3;
    private static final int CB_CONNECT_STATUS = 1, CB_THREAD_STARTED = 4,
            CB_UNBIND = 7, CB_STATUS = 8;
    private static final int BATTERY_INDEX = 8;
    private static final String ACTION_SCREEN_ON =
            "android.intent.action.SCREEN_ON";
    // the only pushes that arrive unprompted are start-acks and live
    // controller traffic - an idle station says nothing, so "dead" can
    // only mean a very long silence. A restart on a live worker is a
    // ~8ms sensor toggle, on a dead one it's the ~28s re-init that
    // brings the station back, so err on the long side
    private static final long THREAD_DEAD_MS = 300000;

    private final Context ctx;
    private final Handler main = new Handler(Looper.getMainLooper());
    // binder calls to the link can block for as long as the remote end
    // stalls - none of them may run on the main or render threads, so
    // every transact goes through this worker
    private final Handler work;
    private volatile IBinder svc;
    private volatile ServiceConnection conn;
    private volatile Listener listener;
    private PowerManager.WakeLock wakeLock;
    // set by the service's callback pushes: any inbound frame means the
    // SPI worker is alive, which is the only time pair/query calls land
    private volatile boolean threadUp;
    // a pair request made before the thread was up - fired when the
    // first callback lands
    private volatile boolean wantPair;
    // last service push (or start request we should give time to land);
    // the poke restart gate runs off this
    private volatile long lastBeatMs;
    // the station bond-table seed only needs to go out once per bind
    private volatile boolean seedTried;
    // per-bind channel bootstrap states. NOT_STARTED/PENDING are non-terminal;
    // the first-up pair/seed action is queued while PENDING and runs exactly
    // once at the terminal outcome, preserving baseline behavior on skip or
    // failure. VERIFIED requires Binder rc==0 plus read-only file/content
    // verification; it is never inferred from the Binder return code alone.
    private static final int PROVISION_NOT_STARTED = 0;
    private static final int PROVISION_PENDING = 1;
    private static final int PROVISION_CALL_RETURNED_SUCCESS = 2;
    private static final int PROVISION_FAILED = 3;
    private static final int PROVISION_SKIPPED = 4;
    private static final int PROVISION_NOT_NEEDED = 5;
    private static final int PROVISION_VERIFIED = 6;
    // per-bind channel bootstrap: generation invalidates stale work/retries,
    // provisionState becomes terminal once a bind's bootstrap outcome is known
    private final Object provisionLock = new Object();
    private volatile int bindGeneration;
    private volatile int provisionState = PROVISION_NOT_STARTED;
    private int provisionAttempts;       // guarded by provisionLock
    private boolean provisionInFlight;   // guarded by provisionLock
    private long provisionNextAttemptMs; // guarded by provisionLock
    private int provisionRetryToken;     // guarded by provisionLock
    private int provisionRetrySeq;       // guarded by provisionLock
    // first-up actions from pushes that arrived while bootstrap was pending;
    // always drained once at the terminal outcome (success, skip, or failure)
    private final List<Runnable> provisionPendingActions =
            new ArrayList<Runnable>();
    private volatile int callbackUid = -1;

    private CvLink(Context c) {
        ctx = c;
        HandlerThread t = new HandlerThread("vrhud.cvlink");
        t.start();
        work = new Handler(t.getLooper());
    }

    static CvLink probe(Context ctx) {
        Intent i = new Intent(ACTION);
        i.setPackage(PKG);
        return ctx.getPackageManager().resolveService(i, 0) != null
                ? new CvLink(ctx) : null;
    }

    // post a link lifecycle event to the main thread; failures are kept
    // so the settings card can show them instead of a stuck overlay
    private void emit(final int event, final int a, final int b) {
        main.post(new Runnable() {
            @Override public void run() {
                Listener l = listener;
                if (l != null) l.onLinkEvent(event, a, b);
            }
        });
    }

    private void fail(int code) {
        Log.w(TAG, "ctrl link op failed: " + code);
        emit(CtrlService.EV_FAIL, code, 0);
    }

    @Override public void attach(Listener l) {
        listener = l;
        // releaseConn() clears conn on disconnect/death/null bind, so a
        // non-null conn is either live or a bind still in flight
        if (conn != null) return;
        conn = new ServiceConnection() {
            @Override public void onServiceConnected(
                    ComponentName n, IBinder b) {
                threadUp = false;
                seedTried = false;
                synchronized (provisionLock) {
                    provisionAttempts = 0;
                    provisionState = PROVISION_NOT_STARTED;
                    provisionInFlight = false;
                    provisionNextAttemptMs = 0L;
                    provisionRetryToken = 0;
                    provisionPendingActions.clear();
                    callbackUid = -1;
                    ++bindGeneration;
                }
                svc = b;
                emit(CtrlService.EV_BOUND, 0, 0);
                final IBinder bound = b;
                work.post(new Runnable() {
                    @Override public void run() {
                        // a stale init queued before a close/re-bind must
                        // not drive a newer binder or a detached one
                        if (svc != bound) return;
                        prevState[0] = -1;
                        prevState[1] = -1;
                        powerStation();
                        // the stock client announces itself with a 4-part
                        // version; anything >= 2.8.0.0 flips the service
                        // into CV2 per-controller reporting
                        transactStr(TR_SET_UNITY, "3.0.0.0");
                        registerCb();
                        // the service powers and wakes the station off
                        // cvReceiver's SCREEN_ON, but the display was up
                        // long before this process existed so the real
                        // broadcast was missed - fire it again or the
                        // station never leaves reset
                        Intent on = new Intent(ACTION_SCREEN_ON);
                        on.setPackage(PKG);
                        ctx.sendBroadcast(on);
                        feedStreams();
                        // the SPI link to the RF station only exists while
                        // this worker runs, so pair/query calls are no-ops
                        // until the first callback push marks it up
                        restartThread();
                        lastBeatMs = android.os.SystemClock.uptimeMillis();
                        if (listener != null) main.post(new Runnable() {
                            @Override public void run() {
                                if (listener != null) listener.onChange();
                            }
                        });
                    }
                });
            }
            @Override public void onServiceDisconnected(
                    ComponentName n) {
                // the process died: drop the binding so a retry or poke
                // can bind fresh instead of sticking on a dead connection
                releaseConn();
                emit(CtrlService.EV_DOWN, 0, 0);
                if (listener != null) listener.onChange();
            }
            // a dead binding never reconnects on its own: drop the conn so
            // the next attach() binds fresh instead of returning early on a
            // zombie connection
            @Override public void onBindingDied(ComponentName n) {
                releaseConn();
                emit(CtrlService.EV_DOWN, 0, 0);
                if (listener != null) listener.onChange();
            }
            @Override public void onNullBinding(ComponentName n) {
                releaseConn();
                fail(0);
                if (listener != null) listener.onChange();
            }
        };
        try {
            Intent i = new Intent(ACTION);
            i.setPackage(PKG);
            if (ctx.bindService(i, conn, Context.BIND_AUTO_CREATE)) {
                holdDisplay();
            } else {
                // a refused bind leaves conn set forever - drop it or no
                // later attach can ever retry
                conn = null;
                fail(0);
            }
        } catch (Throwable t) {
            conn = null;
            Log.w(TAG, "ctrl bind failed", t);
            fail(0);
        }
    }

    @Override public void detach() {
        releaseConn();
    }

    private void releaseConn() {
        svc = null;
        threadUp = false;
        wantPair = false;
        if (conn != null) {
            try { ctx.unbindService(conn); } catch (Throwable ignored) {}
            conn = null;
        }
        if (wakeLock != null && wakeLock.isHeld()) wakeLock.release();
    }

    // the CV service powers its station on SCREEN_ON; nothing keeps a
    // head-worn build from sleeping, so while the link is wanted we hold
    // the display up - same end state stock's session lock produces
    private void holdDisplay() {
        if (wakeLock == null) {
            PowerManager pm =
                    (PowerManager) ctx.getSystemService(Context.POWER_SERVICE);
            wakeLock = pm.newWakeLock(
                    PowerManager.SCREEN_BRIGHT_WAKE_LOCK
                            | PowerManager.ACQUIRE_CAUSES_WAKEUP,
                    "vrhud:ctrl");
            wakeLock.setReferenceCounted(false);
        }
        if (!wakeLock.isHeld()) wakeLock.acquire();
    }

    @Override public boolean bound() { return svc != null; }

    @Override public boolean ready() { return svc != null && threadUp; }

    // the interface token must lead the parcel: callers never write into
    // the request themselves, they pass int args here so the token always
    // lands at offset 0 where the service's enforceInterface reads it
    private Parcel transact(int code, int... args) {
        return transactOn(svc, code, args);
    }

    // Bootstrap pins the IBinder it validated so a reconnect racing the
    // synchronous call cannot redirect transaction 71 to the next bind.
    private Parcel transactOn(IBinder target, int code, int... args) {
        if (target == null) return null;
        Parcel in = Parcel.obtain();
        in.writeInterfaceToken(IFACE);
        for (int a : args) in.writeInt(a);
        Parcel out = Parcel.obtain();
        try {
            if (!target.transact(code, in, out, 0)) {
                out.recycle();
                return null;
            }
            out.readException();
            return out;
        } catch (Throwable t) {
            out.recycle();
            return null;
        } finally {
            in.recycle();
        }
    }

    private void transactStr(int code, String s) {
        Parcel in = Parcel.obtain();
        in.writeInterfaceToken(IFACE);
        in.writeString(s);
        Parcel out = Parcel.obtain();
        try {
            svc.transact(code, in, out, 0);
            out.readException();
            out.recycle();
        } catch (Throwable t) {
            out.recycle();
        } finally {
            in.recycle();
        }
    }

    // every push is oneway with the callback interface token up front;
    // any of them proves the SPI worker is alive
    private final android.os.Binder cb = new android.os.Binder() {
        @Override protected boolean onTransact(int code, Parcel data,
                Parcel reply, int flags) {
            try { data.enforceInterface(CB_IFACE); }
            catch (Throwable t) { return false; }
            callbackUid = android.os.Binder.getCallingUid();
            int a = 0, b = 0;
            try {
                if (code == CB_CONNECT_STATUS) {
                    a = data.readInt();
                    b = data.readInt();
                } else if (code == CB_STATUS || code == CB_UNBIND) {
                    a = data.readInt();
                }
            } catch (Throwable ignored) {}
            lastBeatMs = android.os.SystemClock.uptimeMillis();
            if (!threadUp)
                main.post(new Runnable() {
                    @Override public void run() { onPush(); }
                });
            // callback transaction codes are the callback interface's
            // own oneway methods, not command brackets: 1 connect status
            // (slot, status), 4 thread started, 7 unbind status, 8
            // controller status (2 = scan mode live per R13)
            final int ev;
            switch (code) {
            case CB_CONNECT_STATUS: ev = CtrlService.EV_CB_CONNECT; break;
            case CB_STATUS:         ev = CtrlService.EV_CB_STATUS; break;
            case CB_UNBIND:         ev = CtrlService.EV_CB_UNBIND; break;
            case CB_THREAD_STARTED: ev = CtrlService.EV_CB_THREAD; break;
            default:                ev = 0; break;
            }
            if (ev != 0) emit(ev, a, b);
            return true;
        }
    };

    private void onPush() {
        // busy pushes arrive at ~100Hz while the station works; the
        // listener only cares that the SPI worker exists, which is
        // decided by the first push - firing it per push would churn the
        // card's version and stall the render thread on snapshot calls
        if (threadUp) return;
        threadUp = true;
        emit(CtrlService.EV_READY, 0, 0);
        // select the existing first-up action once, then serialize it behind
        // the one-shot channel bootstrap on the vrhud.cvlink worker
        final boolean firstPair = (wantPair && svc != null);
        final boolean doSeed = (!firstPair && !seedTried);
        if (doSeed) seedTried = true;
        final int gen = bindGeneration;
        final IBinder firstUpBind = svc;
        work.post(new Runnable() {
            @Override public void run() {
                bootstrapChannelsThen(gen, new Runnable() {
                    @Override public void run() {
                        // a reconnect/cancel during bootstrap or retry wins:
                        // never drive the next binder with the old action
                        if (gen != bindGeneration || !threadUp || svc == null
                                || svc != firstUpBind) return;
                        if (firstPair) {
                            // respect a pair cancel during the bootstrap/retry
                            if (wantPair) pairNow();
                        } else if (doSeed) {
                            seedWhitelist();
                        }
                    }
                });
            }
        });
        if (listener != null) listener.onChange();
    }

    // Restore the two channel files through the service's own AIDL setter
    // when they are missing. Runs once per bind on the first callback push,
    // on the existing worker, before pairing/whitelist/active tracking.
    // Provisioning state is tracked separately from the first-up action:
    // pairNow()/seedWhitelist() always run exactly once on the terminal
    // outcome (including skip/failure) to preserve baseline behavior, but
    // only a read-only post-call file check can produce VERIFIED.
    private void bootstrapChannelsThen(final int gen,
            final Runnable firstUpAction) {
        if (!stillBoundGen(gen)) return;
        final boolean terminal;
        synchronized (provisionLock) {
            if (gen != bindGeneration) return;
            if (isProvisionTerminal(provisionState)) {
                terminal = true;
            } else {
                terminal = false;
                if (firstUpAction != null)
                    provisionPendingActions.add(firstUpAction);
                if (provisionInFlight) return;
                long now = android.os.SystemClock.uptimeMillis();
                if (now < provisionNextAttemptMs) {
                    // a duplicate push/wake during the retry delay must not
                    // collapse the spacing or start a second pipeline; its
                    // action (if any) stays queued for the terminal outcome
                    scheduleRetryLocked(gen, provisionNextAttemptMs - now);
                    return;
                }
                // consume any pending retry token; this invocation owns the
                // next attempt (a push can arrive just after the due time)
                provisionRetryToken = 0;
                provisionNextAttemptMs = 0L;
                provisionInFlight = true;
                provisionState = PROVISION_PENDING;
            }
        }
        if (terminal) {
            // a later thread wake on the same bind must not call the setter
            // again, but does keep the existing first-up action semantics
            if (firstUpAction != null) firstUpAction.run();
            return;
        }
        attemptChannelBootstrap(gen);
    }

    private static boolean isProvisionTerminal(int state) {
        return state == PROVISION_NOT_NEEDED
                || state == PROVISION_CALL_RETURNED_SUCCESS
                || state == PROVISION_FAILED
                || state == PROVISION_SKIPPED
                || state == PROVISION_VERIFIED;
    }

    // caller holds provisionLock
    private void scheduleRetryLocked(final int gen, final long delayMs) {
        if (gen != bindGeneration || isProvisionTerminal(provisionState)
                || provisionRetryToken != 0) return;
        final int token = ++provisionRetrySeq;
        provisionRetryToken = token;
        work.postDelayed(new Runnable() {
            @Override public void run() {
                boolean ready = false;
                synchronized (provisionLock) {
                    if (gen != bindGeneration
                            || isProvisionTerminal(provisionState)
                            || token != provisionRetryToken) return;
                    provisionRetryToken = 0;
                    long now = android.os.SystemClock.uptimeMillis();
                    if (now < provisionNextAttemptMs) {
                        scheduleRetryLocked(gen,
                                provisionNextAttemptMs - now);
                        return;
                    }
                    // if the worker/thread went down, leave the pending
                    // action and next-attempt time for the next push to resume
                    if (provisionInFlight || !stillBoundGen(gen)) return;
                    provisionNextAttemptMs = 0L;
                    provisionInFlight = true;
                    provisionState = PROVISION_PENDING;
                    ready = true;
                }
                if (ready) attemptChannelBootstrap(gen);
            }
        }, Math.max(0L, delayMs));
    }

    private void attemptChannelBootstrap(final int gen) {
        if (!stillBoundGen(gen)) {
            releaseProvisionInFlight(gen);
            return;
        }
        if (channelsPresent()) {
            finishProvision(gen, PROVISION_NOT_NEEDED,
                    "channel files already present; provisioning not needed",
                    false);
            return;
        }
        final ChannelProbe left = probeChannel(CH_LEFT_FILE);
        final ChannelProbe right = probeChannel(CH_RIGHT_FILE);
        if (left.state == CH_INACCESSIBLE
                || right.state == CH_INACCESSIBLE) {
            finishProvision(gen, PROVISION_SKIPPED,
                    "channel files inaccessible; skip channel provisioning",
                    true);
            return;
        }
        if (left.state == CH_NOT_REGULAR
                || right.state == CH_NOT_REGULAR) {
            finishProvision(gen, PROVISION_SKIPPED,
                    "channel paths not regular files; skip channel provisioning",
                    true);
            return;
        }
        if (left.state == CH_REGULAR && right.state == CH_REGULAR) {
            finishProvision(gen, PROVISION_NOT_NEEDED,
                    "channel files already present; provisioning not needed",
                    false);
            return;
        }
        final IBinder bindToken = svc;
        String blocked = provisioningBlocker(gen, bindToken, left, right);
        if (blocked != null) {
            finishProvision(gen, PROVISION_SKIPPED, blocked, true);
            return;
        }
        if (!stillBound(gen, bindToken)) {
            releaseProvisionInFlight(gen);
            return;
        }
        Parcel r = transactOn(bindToken, TR_SET_ALL_CHANNEL, CH_LEFT, CH_RIGHT);
        int rc = Integer.MIN_VALUE;
        if (r != null) {
            try { rc = r.readInt(); } catch (Throwable ignored) {}
            r.recycle();
        }
        // transact() is synchronous (including ResetTrack) and can block for
        // ~100ms: discard its result if a disconnect/reconnect won meanwhile
        if (!stillBound(gen, bindToken)) {
            releaseProvisionInFlight(gen);
            Log.w(TAG, "channel provisioning stale after binder call");
            return;
        }
        if (rc == 0) {
            // Binder rc==0 does not prove the native fopen/fwrite/fclose
            // succeeded (their return values are unchecked). Read the two
            // files back read-only before calling channels provisioned; any
            // failure or unavailability remains CALL_RETURNED_SUCCESS only.
            String unverified = verifyProvisionedChannels();
            if (unverified == null) {
                finishProvision(gen, PROVISION_VERIFIED,
                        "channel provisioning ok (verified left=0x01 right=0x02)",
                        false);
            } else {
                finishProvision(gen, PROVISION_CALL_RETURNED_SUCCESS,
                        "channel provisioning binder rc=0 but files not verified: "
                                + unverified,
                        true);
            }
            return;
        }
        boolean retry = false;
        int attempts = 0;
        synchronized (provisionLock) {
            if (gen != bindGeneration
                    || isProvisionTerminal(provisionState)) return;
            if (!stillBound(gen, bindToken)) {
                releaseProvisionInFlightLocked(gen);
                return;
            }
            ++provisionAttempts;
            attempts = provisionAttempts;
            if (rc == -1 && attempts < PROVISION_MAX_ATTEMPTS) {
                provisionInFlight = false;
                provisionNextAttemptMs = android.os.SystemClock.uptimeMillis()
                        + PROVISION_RETRY_MS;
                provisionRetryToken = 0;
                provisionState = PROVISION_PENDING;
                scheduleRetryLocked(gen, PROVISION_RETRY_MS);
                retry = true;
            }
        }
        if (retry) {
            Log.w(TAG, "channel provisioning retry rc=-1 attempt=" + attempts);
            return;
        }
        finishProvision(gen, PROVISION_FAILED,
                "channel provisioning failed rc=" + rc + " attempts=" + attempts,
                true);
    }

    private static void runActions(List<Runnable> actions) {
        for (Runnable action : actions) action.run();
    }

    private boolean stillBoundGen(int gen) {
        return threadUp && svc != null && gen == bindGeneration;
    }

    private boolean stillBound(int gen, IBinder bindToken) {
        return stillBoundGen(gen) && bindToken != null && svc == bindToken;
    }

    // Record a terminal provisioning state, log it, and drain the queued
    // first-up actions exactly once. Every terminal outcome (including skip
    // and failure) preserves baseline pair/seed behavior; only the state
    // field distinguishes NDI provisioning success from fallback.
    private void finishProvision(int gen, int terminalState, String message,
            boolean warning) {
        List<Runnable> actions = completeProvision(gen, terminalState);
        if (actions == null) return;
        if (warning) Log.w(TAG, message);
        else Log.i(TAG, message);
        runActions(actions);
    }

    // returns queued first-up actions on a non-stale terminal outcome
    // (possibly empty), or null when the bind changed and the outcome is stale
    private List<Runnable> completeProvision(final int gen,
            final int terminalState) {
        if (!isProvisionTerminal(terminalState)) return null;
        synchronized (provisionLock) {
            if (gen != bindGeneration) return null;
            provisionState = terminalState;
            provisionInFlight = false;
            provisionNextAttemptMs = 0L;
            provisionRetryToken = 0;
            List<Runnable> actions =
                    new ArrayList<Runnable>(provisionPendingActions);
            provisionPendingActions.clear();
            return actions;
        }
    }

    private void releaseProvisionInFlight(int gen) {
        synchronized (provisionLock) {
            releaseProvisionInFlightLocked(gen);
        }
    }

    // caller holds provisionLock
    private void releaseProvisionInFlightLocked(int gen) {
        if (gen != bindGeneration) return;
        provisionInFlight = false;
        provisionNextAttemptMs = 0L;
        provisionRetryToken = 0;
    }

    // Read-only metadata checks before invoking the native setter. The native
    // path does not null-check fopen(), so every precondition is fail-closed:
    // missing/inaccessible files are distinguished, permissions are inspected
    // but never changed, and the setter only runs when the bound service can
    // actually create/rewrite the files.
    private String provisioningBlocker(final int gen,
            final IBinder bindToken, final ChannelProbe left,
            final ChannelProbe right) {
        if (!stillBound(gen, bindToken))
            return "bind changed before provisioning; skip channel provisioning";
        try {
            if (!bindToken.isBinderAlive() || !bindToken.pingBinder())
                return "binder not ready; skip channel provisioning";
        } catch (Throwable t) {
            return "binder readiness check failed; skip channel provisioning";
        }
        final int svcUid;
        try {
            PackageManager pm = ctx.getPackageManager();
            ApplicationInfo ai = pm.getApplicationInfo(PKG, 0);
            Intent probe = new Intent(ACTION);
            probe.setPackage(PKG);
            if (ai == null || pm.resolveService(probe, 0) == null)
                return "cvservice identity unresolved; skip channel provisioning";
            svcUid = ai.uid;
            if (svcUid != Process.SYSTEM_UID || Process.myUid() != svcUid)
                return "cvservice uid mismatch; skip channel provisioning";
            if (callbackUid != svcUid)
                return "callback uid mismatch; skip channel provisioning";
        } catch (Throwable t) {
            return "cvservice identity check failed; skip channel provisioning";
        }
        String enforce = readSelinuxEnforce();
        if (!"0".equals(enforce))
            return "selinux access not verified (enforce=" + enforce
                    + "); skip channel provisioning";
        final StructStat dir;
        try {
            dir = Os.lstat(NDI_DIR);
        } catch (ErrnoException e) {
            if (e.errno == OsConstants.ENOENT)
                return "ndi dir missing; skip channel provisioning";
            return "ndi dir inaccessible errno=" + e.errno
                    + "; skip channel provisioning";
        } catch (Throwable t) {
            return "ndi dir inaccessible; skip channel provisioning";
        }
        if (dir == null || !OsConstants.S_ISDIR(dir.st_mode))
            return "ndi path not directory; skip channel provisioning";
        if (dir.st_uid != svcUid || dir.st_gid != svcUid)
            return "ndi dir ownership mismatch; skip channel provisioning";
        int need = OsConstants.S_IWUSR | OsConstants.S_IXUSR;
        if ((dir.st_mode & need) != need)
            return "ndi dir not writable by cvservice; skip channel provisioning";
        try {
            StructStatVfs vfs = Os.statvfs(NDI_DIR);
            if (vfs == null || (vfs.f_flag & OsConstants.ST_RDONLY) != 0)
                return "ndi dir mount read-only; skip channel provisioning";
            if (!Os.access(NDI_DIR, OsConstants.W_OK | OsConstants.X_OK))
                return "ndi dir access denied; skip channel provisioning";
        } catch (Throwable t) {
            return "ndi dir access check failed; skip channel provisioning";
        }
        if (left.state == CH_REGULAR
                && !fileWritableBy(left.stat, svcUid))
            return "left channel file not writable by cvservice; skip channel provisioning";
        if (right.state == CH_REGULAR
                && !fileWritableBy(right.stat, svcUid))
            return "right channel file not writable by cvservice; skip channel provisioning";
        try {
            if (left.state == CH_REGULAR
                    && !Os.access(CH_LEFT_FILE, OsConstants.W_OK))
                return "left channel file access denied; skip channel provisioning";
            if (right.state == CH_REGULAR
                    && !Os.access(CH_RIGHT_FILE, OsConstants.W_OK))
                return "right channel file access denied; skip channel provisioning";
        } catch (Throwable t) {
            return "channel file access check failed; skip channel provisioning";
        }
        if (!stillBound(gen, bindToken))
            return "bind changed before setter; skip channel provisioning";
        return null;
    }

    private static boolean fileWritableBy(StructStat st, int svcUid) {
        return st != null && st.st_uid == svcUid
                && (st.st_mode & OsConstants.S_IWUSR) != 0;
    }

    private static String readSelinuxEnforce() {
        java.io.FileDescriptor fd = null;
        try {
            fd = Os.open(SELINUX_ENFORCE, OsConstants.O_RDONLY, 0);
            byte[] buf = new byte[16];
            int n = Os.read(fd, buf, 0, buf.length);
            if (n <= 0) return null;
            int len = 0;
            while (len < n && buf[len] != '\n' && buf[len] != '\r') ++len;
            while (len > 0
                    && (buf[len - 1] == ' ' || buf[len - 1] == '\t')) --len;
            return new String(buf, 0, len, "US-ASCII");
        } catch (Throwable t) {
            return null;
        } finally {
            if (fd != null) {
                try { Os.close(fd); } catch (Throwable ignored) {}
            }
        }
    }

    private boolean channelsPresent() {
        return probeChannel(CH_LEFT_FILE).state == CH_REGULAR
                && probeChannel(CH_RIGHT_FILE).state == CH_REGULAR;
    }

    // Read-only post-call verification. Native setAllControllerChannel returns
    // 0 on its success path without checking fopen/fwrite/fclose results, so
    // only these checks may promote a Binder success to PROVISION_VERIFIED.
    // Returns null when both files match the accepted canonical state, or the
    // first mismatch/unavailability reason. Never writes, creates, chmods, or
    // repairs anything; any check failure leaves the outcome unverified.
    private static String verifyProvisionedChannels() {
        String leftErr = verifyChannelFile(CH_LEFT_FILE, CH_LEFT);
        if (leftErr != null) return "left " + leftErr;
        String rightErr = verifyChannelFile(CH_RIGHT_FILE, CH_RIGHT);
        if (rightErr != null) return "right " + rightErr;
        return null;
    }

    private static String verifyChannelFile(String path, int expected) {
        final StructStat before;
        try {
            before = Os.lstat(path);
        } catch (ErrnoException e) {
            return "lstat errno=" + e.errno;
        } catch (Throwable t) {
            return "lstat failed";
        }
        if (before == null || !OsConstants.S_ISREG(before.st_mode))
            return "not a regular file";
        if (before.st_uid != Process.SYSTEM_UID
                || before.st_gid != Process.SYSTEM_UID)
            return "owner mismatch uid=" + before.st_uid
                    + " gid=" + before.st_gid;
        if ((before.st_mode & 0777) != 0600)
            return "mode mismatch 0"
                    + Integer.toOctalString(before.st_mode & 0777);
        if (before.st_size != 1L)
            return "size=" + before.st_size;
        java.io.FileDescriptor fd = null;
        try {
            fd = Os.open(path, OsConstants.O_RDONLY
                    | OsConstants.O_NOFOLLOW | OsConstants.O_CLOEXEC, 0);
            StructStat after = Os.fstat(fd);
            if (after == null || !OsConstants.S_ISREG(after.st_mode))
                return "fstat not a regular file";
            if (after.st_uid != before.st_uid || after.st_gid != before.st_gid
                    || (after.st_mode & 0777) != 0600
                    || after.st_size != 1L)
                return "metadata changed during check";
            byte[] buf = new byte[2];
            int n = Os.read(fd, buf, 0, buf.length);
            if (n != 1) return "read length=" + n;
            int got = buf[0] & 0xFF;
            if (got != expected)
                return "content 0x" + Integer.toHexString(got)
                        + " expected 0x" + Integer.toHexString(expected);
            return null;
        } catch (ErrnoException e) {
            return "open/read errno=" + e.errno;
        } catch (Throwable t) {
            return "open/read failed";
        } finally {
            if (fd != null) {
                try { Os.close(fd); } catch (Throwable ignored) {}
            }
        }
    }

    private static ChannelProbe probeChannel(String path) {
        try {
            StructStat st = Os.lstat(path);
            if (st != null && OsConstants.S_ISREG(st.st_mode))
                return new ChannelProbe(CH_REGULAR, st);
            return new ChannelProbe(CH_NOT_REGULAR, null);
        } catch (ErrnoException e) {
            if (e.errno == OsConstants.ENOENT)
                return new ChannelProbe(CH_MISSING, null);
            return new ChannelProbe(CH_INACCESSIBLE, null);
        } catch (Throwable t) {
            return new ChannelProbe(CH_INACCESSIBLE, null);
        }
    }

    private static final class ChannelProbe {
        final int state;
        final StructStat stat;
        ChannelProbe(int state, StructStat stat) {
            this.state = state;
            this.stat = stat;
        }
    }

    // the station's bond table is RAM: a power-cycled station forgets
    // every wand the service ever bonded. The service keeps the last
    // bonds in its own persist files, so once the thread is up the
    // whitelist gets pushed back and a stored wand can reconnect on
    // wake instead of needing a fresh scan pair
    private void seedWhitelist() {
        String m1 = readMac("/persist/ndi/ctr1BleMac");
        String m2 = readMac("/persist/ndi/ctr2BleMac");
        if (m1 == null || m2 == null || svc == null) return;
        Parcel in = Parcel.obtain();
        in.writeInterfaceToken(IFACE);
        in.writeString(m1);
        in.writeString(m2);
        Parcel out = Parcel.obtain();
        try {
            svc.transact(TR_USB_PAIR, in, out, 0);
            out.readException();
            out.recycle();
        } catch (Throwable t) {
            out.recycle();
        } finally {
            in.recycle();
        }
    }

    // the file's first six bytes are the raw MAC, the rest is an
    // ASCII id suffix the station doesn't want
    private static String readMac(String path) {
        try {
            java.io.RandomAccessFile f =
                    new java.io.RandomAccessFile(path, "r");
            byte[] b = new byte[6];
            int n = f.read(b);
            f.close();
            if (n < 6) return null;
            return String.format("%02x:%02x:%02x:%02x:%02x:%02x",
                    b[0], b[1], b[2], b[3], b[4], b[5]);
        } catch (Throwable t) {
            return null;
        }
    }

    private void registerCb() {
        Parcel in = Parcel.obtain();
        try {
            in.writeInterfaceToken(IFACE);
            in.writeStrongBinder(cb);
            IBinder s = svc;
            if (s == null || !s.transact(TR_REGISTER_CB, in, null,
                    IBinder.FLAG_ONEWAY))
                fail(TR_REGISTER_CB);
        } catch (Throwable t) {
            fail(TR_REGISTER_CB);
        }
        in.recycle();
    }

    private final int[] prevState = {-1, -1};

    @Override public int poll(SettingsState.CtrlSlot[] slots) {
        if (svc == null || !threadUp) return 0;
        int failed = 0;
        for (int i = 0; i < slots.length; ++i) {
            SettingsState.CtrlSlot c = slots[i];
            Parcel r = transact(TR_CV2_CONN, i);
            if (r == null) {
                // keep the last known link fields; the caller surfaces
                // the transaction failure instead of a fake disconnect
                failed = TR_CV2_CONN;
                continue;
            }
            int st;
            try { st = r.readInt(); }
            catch (Throwable t) {
                r.recycle();
                failed = TR_CV2_CONN;
                continue;
            }
            r.recycle();
            c.state = st;
            if (st != 1) c.input = false;
            // identity rides the connect edge, not the poll: the MAC/SN
            // queries spawn real station tasks and keeping them in the
            // 2s loop starves an open scan window
            if (st == 1 && prevState[i] != 1) {
                c.input = false;
                c.mac = "";
                c.serial = "";
                // the service numbers the two stations 1,2 - left, right
                r = transact(TR_DEV_BLE_MAC, i + 1);
                if (r != null) {
                    try { c.mac = nullToEmpty(r.readString()); }
                    catch (Throwable ignored) {}
                    r.recycle();
                }
                r = transact(TR_CTRL_SN, i);
                if (r != null) {
                    try { c.serial = nullToEmpty(r.readString()); }
                    catch (Throwable ignored) {}
                    r.recycle();
                }
            } else if (st == 0) {
                c.mac = "";
                c.serial = "";
            }
            prevState[i] = st;
            if (st != 1) {
                c.batt = -1;
                c.chg = false;
                continue;
            }
            r = transact(TR_CHARGING, i);
            if (r != null) {
                try { c.chg = r.readInt() != 0; }
                catch (Throwable ignored) {}
                r.recycle();
            }
            // getControllerKeyEvent's int[] carries the battery level at
            // index 8; any non-zero field before it is a live key/input
            // event for this slot
            r = transact(TR_KEY_EVENT, i);
            if (r != null) {
                try {
                    int[] b = r.createIntArray();
                    if (b != null && b.length > BATTERY_INDEX)
                        c.batt = b[BATTERY_INDEX];
                    else if (b != null && b.length > 0)
                        c.batt = b[0];
                    boolean input = false;
                    if (b != null)
                        for (int k = 0; k < b.length; ++k)
                            if (k != BATTERY_INDEX && b[k] != 0) {
                                input = true;
                                break;
                            }
                    if (input) c.input = true;
                } catch (Throwable ignored) {}
                r.recycle();
            }
        }
        if (failed == 0) {
            // both slots connected ends the pair window on the service
            // side too: clear the pending pair latch so poke() can wake
            // a dead worker again, without sending a stop command
            boolean both = slots.length > 0;
            for (SettingsState.CtrlSlot c : slots)
                if (c.state != 1) { both = false; break; }
            if (both) wantPair = false;
        }
        return failed;
    }

    private static String nullToEmpty(String s) {
        return s == null ? "" : s;
    }

    // interrupt closes the native scan; stop clears the service's
    // needstartpairing latch, which interrupt alone leaves set
    private void stopPairingNow() {
        if (svc == null) return;
        Parcel r = transact(TR_INTERRUPT_PAIR);
        if (r == null) fail(TR_INTERRUPT_PAIR);
        else r.recycle();
        r = transact(TR_STOP_PAIR, 0);
        if (r == null) fail(TR_STOP_PAIR);
        else r.recycle();
    }

    @Override public void setPairing(final boolean on) {
        wantPair = on;
        if (!on) {
            // a close is often immediately followed by detach(), which
            // drops the binder - send stop/interrupt before that can
            // happen; SettingsState calls this from its worker thread
            Looper me = Looper.myLooper();
            if (me != null && me != Looper.getMainLooper()) {
                stopPairingNow();
            } else {
                work.post(new Runnable() {
                    @Override public void run() { stopPairingNow(); }
                });
            }
            return;
        }
        work.post(new Runnable() {
            @Override public void run() {
                if (svc == null) {
                    wantPair = false;
                    fail(0);
                    return;
                }
                if (!threadUp) {
                    Parcel r = transact(TR_START_THREAD, 1, 1);
                    if (r == null) {
                        // do not leave the pair latch set after a failed
                        // start: poke() must still be allowed to restart
                        wantPair = false;
                        fail(TR_START_THREAD);
                    } else {
                        r.recycle();
                    }
                    lastBeatMs = android.os.SystemClock.uptimeMillis();
                    return;   // onPush() fires pairNow() once up
                }
                pairNow();
            }
        });
    }

    // the service latches "started" on its SPI worker even when the native
    // thread died or never spawned: bare starts get skipped on the stale
    // flag and the event stream never comes back. Only a stop clears the
    // latch, so every start here is preceded by one
    private void restartThread() {
        Parcel r = transact(TR_STOP_THREAD);
        if (r == null) fail(TR_STOP_THREAD);
        else r.recycle();
        r = transact(TR_START_THREAD, 1, 1);
        if (r == null) fail(TR_START_THREAD);
        else r.recycle();
    }

    // the service latches needstartpairing and ignores every later start
    // while it is set, so a re-tap has to stop first to get a fresh scan
    // window; the arg is the device selector the stock client always
    // passed as 0 for an open scan
    private void pairNow() {
        Parcel r = transact(TR_STOP_PAIR, 0);
        if (r == null) {
            wantPair = false;
            fail(TR_STOP_PAIR);
            return;
        }
        r.recycle();
        r = transact(TR_START_PAIR, 0);
        if (r == null) {
            wantPair = false;
            fail(TR_START_PAIR);
        } else {
            r.recycle();
        }
    }

    @Override public void debugTransact(final int code, final int arg) {
        work.post(new Runnable() {
            @Override public void run() {
                if (svc == null) return;
                Parcel r = transact(code, arg);
                if (r == null) {
                    Log.i(TAG, "tr " + code + " -> null");
                    return;
                }
                StringBuilder sb = new StringBuilder();
                while (r.dataAvail() >= 4)
                    sb.append(r.readInt()).append(' ');
                Log.i(TAG, "tr " + code + " -> " + sb);
                r.recycle();
            }
        });
    }

    // opcode 0x11 pushes two BLE MACs into the station's bond table -
    // the whitelist is RAM state, so a station that lost power comes
    // back empty and only this (or a fresh scan bond) refills it
    @Override public void usbPair(final String mac1, final String mac2) {
        work.post(new Runnable() {
            @Override public void run() {
                if (svc == null) return;
                Parcel in = Parcel.obtain();
                in.writeInterfaceToken(IFACE);
                in.writeString(mac1);
                in.writeString(mac2);
                Parcel out = Parcel.obtain();
                try {
                    svc.transact(TR_USB_PAIR, in, out, 0);
                    out.readException();
                    out.recycle();
                } catch (Throwable t) {
                    out.recycle();
                } finally {
                    in.recycle();
                }
            }
        });
    }

    @Override public void unbindAll() {
        work.post(new Runnable() {
            @Override public void run() {
                if (svc == null) {
                    fail(0);
                    return;
                }
                unbindAllNow();
            }
        });
    }

    private void unbindAllNow() {
        // setControllerUnbind takes the slot index; clear both
        for (int i = 0; i < 2; ++i) {
            Parcel r = transact(TR_UNBIND, i);
            if (r == null) fail(TR_UNBIND);
            else r.recycle();
        }
    }

    // stock's lib powered the station through the eeprom driver's
    // temp_gpio129; that i2c node is disabled on this kernel so the write
    // lands nowhere and the station never leaves reset. The picovr SPI
    // device exposes the same pin - init only chmods it (a sysfs write
    // from an init action can wedge boot; here a stall just costs this
    // worker), so the drive runs from the link layer at attach, where
    // stock powered it anyway
    private static final String STATION_POWER =
            "/sys/bus/spi/devices/spi1.0/picovr_gpio129";

    private void powerStation() {
        try {
            java.io.FileOutputStream f =
                    new java.io.FileOutputStream(STATION_POWER);
            f.write('1');
            f.close();
        } catch (Throwable t) {
            Log.w(TAG, "station power write failed", t);
        }
    }

    // the two enables stock fires once when 6dof tracking engages: the
    // controller-side EM ADC stream (grapadc) and the slpi ssc sensor
    // receive path (ENABLE_RX) - without them the ndi_fpga stream never
    // starts even when everything else is configured. Sent once per
    // bind; they are per-service-life flags, not per-frame
    private void feedStreams() {
        Intent adc = new Intent("android.intent.pvrcon.grapadc");
        adc.setPackage(PKG);
        ctx.sendBroadcast(adc);
        Intent rx = new Intent("pui.settings.action.ENABLE_RX");
        rx.setPackage(PKG);
        rx.putExtra("enable", 1);
        ctx.sendBroadcast(rx);
    }

    // The service only streams controller data while its SPI thread
    // runs, and nothing on this build starts it (the stock shell used
    // to). The render loop pokes when the sharemem flags stop flapping -
    // thread never started, or the service crashed and came back bare.
    // Every start also restarts a live thread, so the native side only
    // calls while the channel is actually quiet.
    @Override public void poke() {
        work.post(new Runnable() {
            @Override public void run() {
                try {
                    // a dead RemoteService never gets re-bound by the
                    // settings card alone; re-attach so the service's
                    // init sequence (SCREEN_ON + thread start) replays
                    if (svc == null && conn == null) attach(listener);
                    // the sharemem stays quiet whenever no controller is
                    // linked, so "quiet" alone can't tell a dead SPI
                    // worker from an idle one - only a long push silence
                    // (and no open scan window) earns a restart
                    long now = android.os.SystemClock.uptimeMillis();
                    if (svc != null && !wantPair &&
                        now - lastBeatMs > THREAD_DEAD_MS) {
                        lastBeatMs = now;
                        // restart kills the worker - drop the flag so the
                        // first push of the new thread re-fires pairNow
                        threadUp = false;
                        Intent on = new Intent(ACTION_SCREEN_ON);
                        on.setPackage(PKG);
                        ctx.sendBroadcast(on);
                        // the broadcast start gets skipped on the
                        // service's stale started flag; the binder
                        // stop+start rebuilds the thread group for real
                        restartThread();
                    }
                    Log.i(TAG, "ctrl thread poked");
                } catch (Throwable t) {
                    Log.e(TAG, "ctrl poke failed", t);
                }
            }
        });
    }
}
