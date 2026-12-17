package gitlab.neosalsa.hud;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.ContentObserver;
import android.media.AudioManager;
import android.net.wifi.ScanResult;
import android.net.wifi.WifiConfiguration;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.util.Log;
import android.view.inputmethod.InputMethodInfo;
import android.view.inputmethod.InputMethodManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipFile;

/*
 * The settings card's platform side. The HUD runs platform signed as
 * android.uid.system, so every write the old settings app routed through
 * a method channel is a direct call here. version() bumps on change;
 * the render thread pulls snap() while the card is up.
 */
public class SettingsState {
    private static final String TAG = "vrhud.set";

    static final int T_WIFI = 0, T_BT = 1, T_MIC = 2, T_NIGHT = 3,
            T_ADB = 4, T_STAY = 5, T_TOUCHES = 6, T_DEBUG_HUD = 7,
            T_DOF6 = 8;
    static final int SL_VOL = 0, SL_BRI = 1, SL_IPD = 2;
    static final int TX_SSID = 0, TX_THEME = 1, TX_ENV = 2, TX_LANG = 3,
            TX_MODEL = 4, TX_ANDROID = 5, TX_HBVER = 6;
    static final int SEC_WIFI = 0, SEC_BT = 1, SEC_CTRL = 2, SEC_ENV = 4;
    static final int FL_WIFI_SCAN = 1, FL_BT_SCAN = 2, FL_CTRL_SCAN = 4,
            FL_CTRL_BOUND = 8, FL_CTRL_READY = 16, FL_CTRL_ACTIVE = 32,
            FL_CTRL_FAILED = 64, FL_CTRL_CANCELLED = 128,
            FL_CTRL_TIMEOUT = 256;
    // keep in step with src/set/item.h's SetCtrlPhase
    static final int SCP_IDLE = 0, SCP_CONNECTED = 1, SCP_SCAN_REQ = 2,
            SCP_SCANNING = 3, SCP_DETECTED = 4, SCP_INPUT = 5,
            SCP_BINDING = 6, SCP_STARTING = 7, SCP_FAILED = 8,
            SCP_CANCELLED = 9, SCP_TIMEOUT = 10;
    static final int WSEC_OPEN = 0, WSEC_WEP = 1, WSEC_WPA = 2;

    private static final String SHOW_TOUCHES = "show_touches";
    private static final String DEBUG_HUD = "hibiscus_debug_hud";
    private static final String IPD = "hibiscus_ipd";
    private static final float IPD_DEFAULT_MM = 63.5f;
    private static final String DOF = "hibiscus_dof";
    private static final String THEME = "hibiscus_theme";
    private static final String HOME_ENV = "hibiscus_environment";
    private static final String SYSTEM_LOCALES = "system_locales";
    private static final String ENV_DIR = "/data/local/tmp/hibiscus/envs";
    private static final String HB_RELEASE = "/system/etc/hibiscus-release";
    private static final String XP_PREFIX = "hibiscus_xp_";

    // the Experimental section's registry: each entry is a feature flag
    // persisted in Settings.Global under XP_PREFIX + id and surfaced as
    // a row. Features land here as they ship.
    private static final class XpDef {
        final String id; final int nameRes, descRes;
        XpDef(String i, int n, int d) { id = i; nameRes = n; descRes = d; }
    }
    private static final XpDef[] XP_DEFS = {
        new XpDef("ffr", R.string.set_xp_ffr_name, R.string.set_xp_ffr_desc),
    };

    private static final long POLL_MS = 2000;
    private static final long SCAN_TIMEOUT_MS = 60_000;

    public static class Snap {
        public int toggles;
        public int flags;
        public float vol, bri, ipd;
        public String[] texts;
        public WifiNet[] wifi;
        public BtDev[] bt;
        public ImeEnt[] imes;
        public EnvEnt[] envs;
        public XpEnt[] xp;
        public CtrlSlot[] ctrl;
    }
    public static class WifiNet {
        public String ssid; public int sec; public int level;
        public boolean conn; public int saved;
    }
    public static class BtDev {
        public String name; public String addr;
        public boolean bonded; public boolean conn;
    }
    public static class ImeEnt {
        public String id; public String label; public boolean active;
    }
    public static class EnvEnt {
        public String id; public String name; public int st;
    }
    public static class XpEnt {
        public String id; public String name; public String desc;
        public boolean on;
    }
    public static class CtrlSlot {
        public int state;       // raw link state: 0 idle, 1 connected, 2 link
        public int phase;       // explicit SCP_* display phase
        public int err;         // 0 none, else failed transaction/op code
        public int batt; public boolean chg;
        public boolean input;   // a key/input event was seen on this link
        public String mac; public String serial;
    }

    private final Context ctx;
    private final Handler main = new Handler(Looper.getMainLooper());
    // system and link calls all ride this worker - the methods that
    // reach them can be invoked from the render thread, and a stalled
    // service must never stall the frame loop or the key filter's main
    // thread
    private final Handler work;
    private volatile int ver;
    private volatile int section = -1;

    private volatile boolean wifiScanning;
    private volatile boolean btDiscovering;
    private final Map<String, String> discovered = new LinkedHashMap<>();
    private final java.util.Set<String> aclLinked = new java.util.HashSet<>();

    private final CtrlService ctrlLink;
    // explicit link/scan lifecycle: requested is ours, active comes only
    // from the service's feedbackControllerStatus(2) callback. The card
    // never infers "pairing" from a poll slot or flips a local flag.
    private volatile boolean ctrlScanReq;
    private volatile boolean ctrlScanActive;
    private volatile boolean ctrlBound;
    private volatile boolean ctrlReady;
    private volatile boolean ctrlCancelled;
    private volatile boolean ctrlTimedOut;
    private volatile int ctrlErr;
    private volatile int ctrlPollErr;
    private final CtrlSlot[] ctrl = {new CtrlSlot(), new CtrlSlot()};

    private final Runnable ctrlPoll = new Runnable() {
        @Override public void run() {
            if (!ctrlLink.bound() || section < 0) return;
            pollCtrl();
            if (ctrlLink.bound() && section >= 0)
                work.postDelayed(this, POLL_MS);
        }
    };
    // poll kicks run on the work thread, so a burst of events can never
    // leave two delayed poll chains running
    private final Runnable ctrlKick = new Runnable() {
        @Override public void run() {
            work.removeCallbacks(ctrlPoll);
            if (ctrlLink.bound() && section >= 0) work.post(ctrlPoll);
        }
    };
    private void kickCtrlPoll() {
        work.removeCallbacks(ctrlKick);
        work.post(ctrlKick);
    }
    private final Runnable ctrlScanTimeout = new Runnable() {
        @Override public void run() {
            if (!ctrlScanReq && !ctrlScanActive) return;
            ctrlScanReq = false;
            ctrlScanActive = false;
            ctrlTimedOut = true;
            ctrlCancelled = false;
            pendingScan = false;
            main.removeCallbacks(ctrlScanTimeout);
            refreshCtrlPhases();
            // the service's own pair latch survives the timeout, so the
            // scan has to be closed there too or a later tap lands on
            // "already in startPairingMode" and never re-opens the window
            work.post(new Runnable() {
                @Override public void run() { ctrlLink.setPairing(false); }
            });
            bump();
        }
    };

    private void armCtrlScanTimeout() {
        main.removeCallbacks(ctrlScanTimeout);
        main.postDelayed(ctrlScanTimeout, SCAN_TIMEOUT_MS);
    }

    // a link state change can both refresh the card and (re)start the
    // poll loop - it self-gates on bound() when the bind drops again
    private final CtrlService.Listener ctrlListener =
            new CtrlService.Listener() {
        @Override public void onChange() {
            if (section < 0) return;
            kickCtrlPoll();
            if (pendingScan && ctrlLink.bound()) {
                pendingScan = false;
                if (ctrlScanReq) work.post(new Runnable() {
                    @Override public void run() {
                        ctrlLink.setPairing(true);
                    }
                });
            }
            bump();
        }

        @Override public void onLinkEvent(int event, int a, int b) {
            if (section < 0) return;
            boolean poll = false;
            boolean reset = false;
            switch (event) {
            case CtrlService.EV_BOUND:
                ctrlBound = true;
                ctrlReady = ctrlLink.ready();
                ctrlErr = 0;
                ctrlPollErr = 0;
                if (pendingScan) {
                    pendingScan = false;
                    if (ctrlScanReq) work.post(new Runnable() {
                        @Override public void run() {
                            ctrlLink.setPairing(true);
                        }
                    });
                }
                poll = true;
                reset = true;
                break;
            case CtrlService.EV_DOWN:
                // losing the service is an explicit failure, never an
                // indefinite "binding" state
                ctrlBound = false;
                ctrlReady = false;
                ctrlScanReq = false;
                ctrlScanActive = false;
                ctrlTimedOut = false;
                ctrlCancelled = false;
                ctrlErr = a != 0 ? a : 1;
                ctrlPollErr = 0;
                pendingScan = false;
                main.removeCallbacks(ctrlScanTimeout);
                reset = true;
                break;
            case CtrlService.EV_READY:
                ctrlBound = true;
                ctrlReady = true;
                ctrlErr = 0;
                poll = true;
                break;
            case CtrlService.EV_FAIL:
                ctrlErr = a != 0 ? a : 1;
                ctrlScanReq = false;
                ctrlScanActive = false;
                pendingScan = false;
                main.removeCallbacks(ctrlScanTimeout);
                break;
            case CtrlService.EV_CB_CONNECT:
                // feedbackConnectStatus(slot, status) only prompts a
                // poll; the poll loop still closes the scan window only
                // once both slots read connected (R13 behaviour), so
                // one connect cannot hide a scan.
                poll = true;
                break;
            case CtrlService.EV_CB_STATUS:
                // feedbackControllerStatus: 2 is the station confirming
                // it entered pair scan (R13 ControllerClient.kt). It is
                // not a connection state; other values leave the state
                // unchanged. A late 2 after cancel/timeout must not
                // reopen a closed window.
                if (a == 2 && !ctrlCancelled && !ctrlTimedOut) {
                    ctrlScanReq = true;
                    ctrlScanActive = true;
                    ctrlTimedOut = false;
                    ctrlCancelled = false;
                    ctrlErr = 0;
                    pendingScan = false;
                    armCtrlScanTimeout();
                    poll = true;
                }
                break;
            case CtrlService.EV_CB_UNBIND:
                // R13 feedbackControllerUnbind only refreshes the link;
                // the poll decides whether a slot actually dropped
                poll = true;
                break;
            case CtrlService.EV_CB_THREAD:
                ctrlBound = true;
                ctrlReady = true;
                ctrlErr = 0;
                poll = true;
                break;
            default:
                break;
            }
            if (reset) resetCtrlSlots();
            refreshCtrlPhases();
            if (poll) kickCtrlPoll();
            bump();
        }
    };

    private volatile boolean pendingScan;

    private final BroadcastReceiver rx = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            final String a = i.getAction();
            if (WifiManager.SCAN_RESULTS_AVAILABLE_ACTION.equals(a))
                wifiScanning = false;
            else if (BluetoothAdapter.ACTION_DISCOVERY_STARTED.equals(a)) {
                synchronized (discovered) { discovered.clear(); }
                btDiscovering = true;
            } else if (BluetoothAdapter.ACTION_DISCOVERY_FINISHED.equals(a)) {
                btDiscovering = false;
            } else if (BluetoothDevice.ACTION_FOUND.equals(a)) {
                BluetoothDevice d =
                        i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                if (d != null) {
                    String name = i.getStringExtra(BluetoothDevice.EXTRA_NAME);
                    if (name == null) name = safeName(d);
                    synchronized (discovered) {
                        discovered.put(d.getAddress(),
                                name != null ? name : d.getAddress());
                    }
                }
            } else if (BluetoothDevice.ACTION_BOND_STATE_CHANGED.equals(a)) {
                BluetoothDevice d =
                        i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                if (d != null && i.getIntExtra(
                        BluetoothDevice.EXTRA_BOND_STATE,
                        BluetoothDevice.BOND_NONE) ==
                        BluetoothDevice.BOND_BONDED)
                    synchronized (discovered) {
                        discovered.remove(d.getAddress());
                    }
            } else if (BluetoothDevice.ACTION_ACL_CONNECTED.equals(a)) {
                BluetoothDevice d =
                        i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                if (d != null) synchronized (aclLinked) {
                    aclLinked.add(d.getAddress());
                }
            } else if (BluetoothDevice.ACTION_ACL_DISCONNECTED.equals(a)) {
                BluetoothDevice d =
                        i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                if (d != null) synchronized (aclLinked) {
                    aclLinked.remove(d.getAddress());
                }
            }
            bump();
        }
    };

    private final ContentObserver obs =
            new ContentObserver(new Handler(Looper.getMainLooper())) {
        @Override public void onChange(boolean self) { bump(); }
    };

    SettingsState(Context c) {
        ctx = c;
        HandlerThread wt = new HandlerThread("vrhud.set");
        wt.start();
        work = new Handler(wt.getLooper());
        ctrlLink = CtrlService.detect(c);
        IntentFilter f = new IntentFilter();
        f.addAction(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION);
        f.addAction(WifiManager.NETWORK_STATE_CHANGED_ACTION);
        f.addAction(WifiManager.WIFI_STATE_CHANGED_ACTION);
        f.addAction(BluetoothAdapter.ACTION_STATE_CHANGED);
        f.addAction(BluetoothAdapter.ACTION_DISCOVERY_STARTED);
        f.addAction(BluetoothAdapter.ACTION_DISCOVERY_FINISHED);
        f.addAction(BluetoothDevice.ACTION_FOUND);
        f.addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED);
        f.addAction(BluetoothDevice.ACTION_ACL_CONNECTED);
        f.addAction(BluetoothDevice.ACTION_ACL_DISCONNECTED);
        c.registerReceiver(rx, f);
        String[] keys = {Settings.System.SCREEN_BRIGHTNESS,
                AudioManager.STREAM_MUSIC + "", DEBUG_HUD, SHOW_TOUCHES,
                IPD, DOF, THEME, HOME_ENV,
                Settings.Global.STAY_ON_WHILE_PLUGGED_IN,
                Settings.Global.ADB_ENABLED, SYSTEM_LOCALES,
                Settings.Secure.DEFAULT_INPUT_METHOD,
                Settings.Secure.ENABLED_INPUT_METHODS};
        for (String k : keys)
            try {
                c.getContentResolver().registerContentObserver(
                        Settings.Global.getUriFor(k), false, obs);
            } catch (Throwable t) {
                try {
                    c.getContentResolver().registerContentObserver(
                            Settings.System.getUriFor(k), false, obs);
                } catch (Throwable t2) {
                    try {
                        c.getContentResolver().registerContentObserver(
                                Settings.Secure.getUriFor(k), false, obs);
                    } catch (Throwable ignored) {}
                }
            }
        for (String u : new String[]{"content://settings/system",
                "content://settings/secure", "content://settings/global"})
            c.getContentResolver().registerContentObserver(
                    android.net.Uri.parse(u), true, obs);
    }

    private synchronized void bump() { ver++; }

    public int version() { return ver; }

    public void section(final int s) {
        if (s < 0) { closed(); return; }
        section = s;
        work.post(new Runnable() {
            @Override public void run() {
                ctrlLink.attach(ctrlListener);
                if (s == SEC_WIFI) wifiScan();
                else if (s == SEC_BT) btScan();
            }
        });
        bump();
    }

    public void closed() {
        section = -1;
        pendingScan = false;
        ctrlScanReq = false;
        ctrlScanActive = false;
        ctrlCancelled = false;
        ctrlTimedOut = false;
        ctrlErr = 0;
        ctrlPollErr = 0;
        ctrlBound = false;
        ctrlReady = false;
        main.removeCallbacks(ctrlScanTimeout);
        work.removeCallbacks(ctrlKick);
        work.removeCallbacks(ctrlPoll);
        resetCtrlSlots();
        work.post(new Runnable() {
            @Override public void run() {
                // drop the service-side pair latch as well - the binder
                // lives past the card, and a scan left open would
                // swallow the next tap
                ctrlLink.setPairing(false);
                ctrlLink.detach();
            }
        });
        bump();
    }

    // service teardown: drop the receiver, every settings observer, the
    // controller bind and the pending scan/poll callbacks
    public void close() {
        closed();
        try { ctx.unregisterReceiver(rx); } catch (Throwable ignored) {}
        ctx.getContentResolver().unregisterContentObserver(obs);
        work.removeCallbacks(ctrlPoll);
        work.removeCallbacks(ctrlKick);
        main.removeCallbacks(ctrlScanTimeout);
    }

    // ----------------------------------------------------- snapshot

    public Snap snap() {
        Snap s = new Snap();
        final WifiManager wm = (WifiManager)
                ctx.getSystemService(Context.WIFI_SERVICE);
        final BluetoothAdapter ba = BluetoothAdapter.getDefaultAdapter();
        final AudioManager am = (AudioManager)
                ctx.getSystemService(Context.AUDIO_SERVICE);
        int t = 0;
        if (wm != null && wm.isWifiEnabled()) t |= 1 << T_WIFI;
        if (ba != null && ba.isEnabled()) t |= 1 << T_BT;
        if (am != null && !am.isMicrophoneMute()) t |= 1 << T_MIC;
        if (getInt(SHOW_TOUCHES, 0, "system") != 0) t |= 1 << T_TOUCHES;
        if (getGlobal(DEBUG_HUD, 0) != 0) t |= 1 << T_DEBUG_HUD;
        if ("6dof".equalsIgnoreCase(getGlobalStr(DOF, "")))
            t |= 1 << T_DOF6;
        s.toggles = t;
        s.vol = am == null ? 0.5f :
                (float) am.getStreamVolume(AudioManager.STREAM_MUSIC) /
                Math.max(1, am.getStreamMaxVolume(AudioManager.STREAM_MUSIC));
        s.bri = sysFloat(Settings.System.SCREEN_BRIGHTNESS, 128) / 255f;
        s.ipd = globalFloat(IPD, IPD_DEFAULT_MM);
        s.flags = (wifiScanning ? FL_WIFI_SCAN : 0)
                | (btDiscovering ? FL_BT_SCAN : 0)
                | (ctrlScanReq ? FL_CTRL_SCAN : 0)
                | (ctrlBound ? FL_CTRL_BOUND : 0)
                | (ctrlReady ? FL_CTRL_READY : 0)
                | (ctrlScanActive ? FL_CTRL_ACTIVE : 0)
                | (ctrlErr != 0 || ctrlPollErr != 0
                        ? FL_CTRL_FAILED : 0)
                | (ctrlCancelled ? FL_CTRL_CANCELLED : 0)
                | (ctrlTimedOut ? FL_CTRL_TIMEOUT : 0);
        String ssid = "";
        if (wm != null) {
            WifiInfo wi = wm.getConnectionInfo();
            if (wi != null && wi.getSSID() != null)
                ssid = wi.getSSID().replace("\"", "");
        }
        s.texts = new String[]{ssid,
                getGlobalStr(THEME, "dark"), getGlobalStr(HOME_ENV,
                "passthrough"), localeTag(), Build.MODEL,
                Build.VERSION.RELEASE, hbVer()};
        s.wifi = wifiNets(wm, ssid);
        s.bt = btDevs(ba);
        s.imes = imeList();
        s.envs = envList();
        s.xp = xpList();
        synchronized (ctrl) {
            s.ctrl = new CtrlSlot[]{copy(ctrl[0]), copy(ctrl[1])};
        }
        return s;
    }

    private static CtrlSlot copy(CtrlSlot c) {
        CtrlSlot o = new CtrlSlot();
        copyInto(o, c);
        return o;
    }

    private int getGlobal(String key, int def) {
        try {
            return Settings.Global.getInt(ctx.getContentResolver(), key, def);
        } catch (Throwable t) { return def; }
    }

    private String getGlobalStr(String key, String def) {
        try {
            String v = Settings.Global.getString(ctx.getContentResolver(),
                    key);
            return v == null ? def : v;
        } catch (Throwable t) { return def; }
    }

    private int getInt(String key, int def, String which) {
        try {
            if ("system".equals(which))
                return Settings.System.getInt(ctx.getContentResolver(), key, def);
            return getGlobal(key, def);
        } catch (Throwable t) { return def; }
    }

    private float sysFloat(String key, float def) {
        try {
            return Settings.System.getFloat(ctx.getContentResolver(), key, def);
        } catch (Throwable t) { return def; }
    }

    private float globalFloat(String key, float def) {
        try {
            return Float.parseFloat(getGlobalStr(key, "" + def));
        } catch (Throwable t) { return def; }
    }

    private String localeTag() {
        String tag = getGlobalStr(SYSTEM_LOCALES, "");
        if (tag.isEmpty()) tag = Locale.getDefault().toLanguageTag();
        return tag;
    }

    private String hbVer() {
        try (BufferedReader r =
                new BufferedReader(new FileReader(HB_RELEASE))) {
            String line, out = "", bare = "";
            while ((line = r.readLine()) != null) {
                if (line.startsWith("VERSION="))
                    out = line.substring(8).replace("\"", "");
                else if (bare.isEmpty() && !line.trim().isEmpty())
                    bare = line.trim();
            }
            return out.isEmpty() ? bare : out;
        } catch (Throwable t) { return ""; }
    }

    // ----------------------------------------------------- wifi

    private static int secOf(ScanResult r) {
        if (r.capabilities == null) return WSEC_OPEN;
        if (r.capabilities.contains("WEP")) return WSEC_WEP;
        if (r.capabilities.contains("WPA") || r.capabilities.contains("PSK"))
            return WSEC_WPA;
        return WSEC_OPEN;
    }

    private WifiNet[] wifiNets(WifiManager wm, String connSsid) {
        List<WifiNet> out = new ArrayList<>();
        if (wm == null) return out.toArray(new WifiNet[0]);
        Map<String, Integer> saved = new LinkedHashMap<>();
        try {
            List<WifiConfiguration> cfgs = wm.getConfiguredNetworks();
            if (cfgs != null)
                for (WifiConfiguration c : cfgs)
                    if (c.SSID != null)
                        saved.put(c.SSID.replace("\"", ""), c.networkId);
        } catch (Throwable ignored) {}
        try {
            List<ScanResult> rs = wm.getScanResults();
            if (rs != null)
                for (ScanResult r : rs) {
                    if (r.SSID == null || r.SSID.isEmpty()) continue;
                    WifiNet n = new WifiNet();
                    n.ssid = r.SSID;
                    n.sec = secOf(r);
                    n.level = WifiManager.calculateSignalLevel(r.level, 5);
                    n.conn = r.SSID.equals(connSsid);
                    Integer id = saved.remove(r.SSID);
                    n.saved = id == null ? -1 : id;
                    out.add(n);
                }
        } catch (Throwable ignored) {}
        for (Map.Entry<String, Integer> en : saved.entrySet()) {
            WifiNet n = new WifiNet();
            n.ssid = en.getKey();
            n.sec = WSEC_WPA;
            n.level = -1;
            n.conn = false;
            n.saved = en.getValue();
            out.add(n);
        }
        return out.toArray(new WifiNet[0]);
    }

    public void wifiScan() {
        WifiManager wm = (WifiManager)
                ctx.getSystemService(Context.WIFI_SERVICE);
        if (wm == null || !wm.isWifiEnabled()) return;
        try {
            wifiScanning = wm.startScan();
        } catch (Throwable t) { wifiScanning = false; }
        bump();
    }

    public void wifiJoin(String ssid, int sec, String pw) {
        WifiManager wm = (WifiManager)
                ctx.getSystemService(Context.WIFI_SERVICE);
        if (wm == null) return;
        try {
            List<WifiConfiguration> cfgs = wm.getConfiguredNetworks();
            if (cfgs != null)
                for (WifiConfiguration c : cfgs) {
                    if (c.SSID == null) continue;
                    if (c.SSID.replace("\"", "").equals(ssid)) {
                        wm.enableNetwork(c.networkId, true);
                        bump();
                        return;
                    }
                }
            WifiConfiguration c = new WifiConfiguration();
            c.SSID = "\"" + ssid + "\"";
            if (sec == WSEC_OPEN) c.allowedKeyManagement.set(
                    WifiConfiguration.KeyMgmt.NONE);
            else {
                c.allowedKeyManagement.set(WifiConfiguration.KeyMgmt.WPA_PSK);
                if (pw != null && !pw.isEmpty())
                    c.preSharedKey = "\"" + pw + "\"";
            }
            int id = wm.addNetwork(c);
            if (id >= 0) {
                wm.enableNetwork(id, true);
                wm.reconnect();
            }
        } catch (Throwable t) {
            Log.w(TAG, "wifiJoin failed", t);
        }
        bump();
    }

    public void wifiForget(int netId) {
        WifiManager wm = (WifiManager)
                ctx.getSystemService(Context.WIFI_SERVICE);
        if (wm == null) return;
        try { wm.removeNetwork(netId); wm.reconnect(); }
        catch (Throwable ignored) {}
        bump();
    }

    // ----------------------------------------------------- bt

    private static String safeName(BluetoothDevice d) {
        try { return d.getName(); } catch (Throwable t) { return null; }
    }

    private BtDev[] btDevs(BluetoothAdapter ba) {
        List<BtDev> out = new ArrayList<>();
        if (ba == null) return out.toArray(new BtDev[0]);
        java.util.Set<String> linked;
        synchronized (aclLinked) { linked = new java.util.HashSet<>(aclLinked); }
        try {
            for (BluetoothDevice d : ba.getBondedDevices()) {
                BtDev b = new BtDev();
                b.name = safeName(d);
                if (b.name == null) b.name = "";
                b.addr = d.getAddress();
                b.bonded = true;
                b.conn = linked.contains(d.getAddress());
                synchronized (discovered) { discovered.remove(b.addr); }
                out.add(b);
            }
        } catch (Throwable ignored) {}
        synchronized (discovered) {
            for (Map.Entry<String, String> en : discovered.entrySet()) {
                BtDev b = new BtDev();
                b.name = en.getValue();
                b.addr = en.getKey();
                b.bonded = false;
                b.conn = linked.contains(b.addr);
                out.add(b);
            }
        }
        return out.toArray(new BtDev[0]);
    }

    public void btScan() {
        BluetoothAdapter ba = BluetoothAdapter.getDefaultAdapter();
        if (ba == null || !ba.isEnabled()) return;
        try {
            if (ba.isDiscovering()) ba.cancelDiscovery();
            ba.startDiscovery();
        } catch (Throwable ignored) {}
        bump();
    }

    public void btPair(String addr) {
        BluetoothAdapter ba = BluetoothAdapter.getDefaultAdapter();
        if (ba == null) return;
        try {
            BluetoothDevice d = ba.getRemoteDevice(addr);
            if (d != null) d.createBond();
        } catch (Throwable ignored) {}
        bump();
    }

    public void btUnpair(String addr) {
        BluetoothAdapter ba = BluetoothAdapter.getDefaultAdapter();
        if (ba == null) return;
        try {
            BluetoothDevice d = ba.getRemoteDevice(addr);
            if (d != null)
                d.getClass().getMethod("removeBond").invoke(d);
            synchronized (aclLinked) { aclLinked.remove(addr); }
        } catch (Throwable ignored) {}
        bump();
    }

    // ----------------------------------------------------- ime / env

    private ImeEnt[] imeList() {
        InputMethodManager imm = (InputMethodManager)
                ctx.getSystemService(Context.INPUT_METHOD_SERVICE);
        List<ImeEnt> out = new ArrayList<>();
        if (imm == null) return out.toArray(new ImeEnt[0]);
        String cur = Settings.Secure.getString(ctx.getContentResolver(),
                Settings.Secure.DEFAULT_INPUT_METHOD);
        try {
            for (InputMethodInfo i : imm.getEnabledInputMethodList()) {
                ImeEnt e = new ImeEnt();
                e.id = i.getId();
                CharSequence l = i.loadLabel(ctx.getPackageManager());
                e.label = l == null ? e.id : l.toString();
                e.active = e.id.equals(cur);
                out.add(e);
            }
        } catch (Throwable ignored) {}
        return out.toArray(new ImeEnt[0]);
    }

    public void imePick(String id) {
        try {
            Settings.Secure.putString(ctx.getContentResolver(),
                    Settings.Secure.DEFAULT_INPUT_METHOD, id);
            String en = Settings.Secure.getString(ctx.getContentResolver(),
                    Settings.Secure.ENABLED_INPUT_METHODS);
            if (en == null || !en.contains(id))
                Settings.Secure.putString(ctx.getContentResolver(),
                        Settings.Secure.ENABLED_INPUT_METHODS,
                        en == null || en.isEmpty() ? id : en + ":" + id);
        } catch (Throwable ignored) {}
        bump();
    }

    private EnvEnt[] envList() {
        List<EnvEnt> out = new ArrayList<>();
        File[] files = new File(ENV_DIR).listFiles();
        if (files == null) return out.toArray(new EnvEnt[0]);
        for (File f : files) {
            if (!f.getName().endsWith(".zip")) continue;
            EnvEnt e = new EnvEnt();
            e.id = f.getName().substring(0, f.getName().length() - 4);
            e.name = e.id;
            e.st = envStatus(f);
            out.add(e);
        }
        return out.toArray(new EnvEnt[0]);
    }

    private static int envStatus(File f) {
        try {
            ZipFile z = new ZipFile(f);
            boolean hasMap = z.getEntry("map.obj") != null;
            boolean hasMeta = z.getEntry("meta.ini") != null;
            z.close();
            return hasMap ? 0 : hasMeta ? 2 : 1;
        } catch (Throwable t) { return 1; }
    }

    public void envDelete(String id) {
        try { new File(ENV_DIR, id + ".zip").delete(); }
        catch (Throwable ignored) {}
        bump();
    }

    // ----------------------------------------------------- experimental

    private XpEnt[] xpList() {
        XpEnt[] out = new XpEnt[XP_DEFS.length];
        for (int i = 0; i < XP_DEFS.length; ++i) {
            XpDef d = XP_DEFS[i];
            XpEnt e = new XpEnt();
            e.id = d.id;
            e.name = ctx.getString(d.nameRes);
            e.desc = ctx.getString(d.descRes);
            e.on = "1".equals(getGlobalStr(XP_PREFIX + d.id, "0"));
            out[i] = e;
        }
        return out;
    }

    public void xpToggle(String id, boolean on) {
        for (XpDef d : XP_DEFS)
            if (d.id.equals(id)) {
                try {
                    Settings.Global.putString(ctx.getContentResolver(),
                            XP_PREFIX + id, on ? "1" : "0");
                } catch (Throwable t) {
                    Log.w(TAG, "xpToggle " + id + " denied", t);
                }
                break;
            }
        bump();
    }

    // ----------------------------------------------------- writes

    public void toggle(int id, boolean on) {
        try {
            switch (id) {
            case T_WIFI: {
                WifiManager wm = (WifiManager)
                        ctx.getSystemService(Context.WIFI_SERVICE);
                if (wm != null) wm.setWifiEnabled(on);
                if (on) wifiScan();
                break;
            }
            case T_BT: {
                BluetoothAdapter ba = BluetoothAdapter.getDefaultAdapter();
                if (ba != null) {
                    if (on) ba.enable(); else ba.disable();
                }
                break;
            }
            case T_MIC: {
                AudioManager am = (AudioManager)
                        ctx.getSystemService(Context.AUDIO_SERVICE);
                if (am != null) am.setMicrophoneMute(!on);
                break;
            }
            case T_TOUCHES:
                Settings.System.putInt(ctx.getContentResolver(),
                        SHOW_TOUCHES, on ? 1 : 0);
                break;
            case T_DEBUG_HUD:
                Settings.Global.putInt(ctx.getContentResolver(),
                        DEBUG_HUD, on ? 1 : 0);
                break;
            case T_DOF6:
                Settings.Global.putString(ctx.getContentResolver(),
                        DOF, on ? "6dof" : "3dof");
                break;
            case T_ADB:
                Settings.Global.putInt(ctx.getContentResolver(),
                        Settings.Global.ADB_ENABLED, on ? 1 : 0);
                break;
            case T_STAY:
                Settings.Global.putInt(ctx.getContentResolver(),
                        Settings.Global.STAY_ON_WHILE_PLUGGED_IN,
                        on ? 1 : 0);
                break;
            default:
                break;
            }
        } catch (Throwable t) {
            Log.w(TAG, "toggle " + id + " denied", t);
        }
        bump();
    }

    public void slider(int id, float v) {
        try {
            switch (id) {
            case SL_VOL: {
                AudioManager am = (AudioManager)
                        ctx.getSystemService(Context.AUDIO_SERVICE);
                if (am != null) {
                    int mx = am.getStreamMaxVolume(
                            AudioManager.STREAM_MUSIC);
                    am.setStreamVolume(AudioManager.STREAM_MUSIC,
                            Math.round(v * mx), 0);
                }
                break;
            }
            case SL_BRI:
                Settings.System.putInt(ctx.getContentResolver(),
                        Settings.System.SCREEN_BRIGHTNESS_MODE,
                        Settings.System.SCREEN_BRIGHTNESS_MODE_MANUAL);
                Settings.System.putInt(ctx.getContentResolver(),
                        Settings.System.SCREEN_BRIGHTNESS,
                        Math.round(v * 255));
                break;
            case SL_IPD:
                Settings.Global.putFloat(ctx.getContentResolver(),
                        IPD, v);
                break;
            default:
                break;
            }
        } catch (Throwable t) {
            Log.w(TAG, "slider " + id + " denied", t);
        }
        bump();
    }

    public void text(int id, String v) {
        try {
            switch (id) {
            case TX_THEME:
                Settings.Global.putString(ctx.getContentResolver(), THEME, v);
                break;
            case TX_ENV:
                Settings.Global.putString(ctx.getContentResolver(),
                        HOME_ENV, v);
                break;
            case TX_LANG: {
                String cur = getGlobalStr(SYSTEM_LOCALES, "");
                Settings.Global.putString(ctx.getContentResolver(),
                        SYSTEM_LOCALES,
                        cur.isEmpty() ? v : v + "," + cur);
                break;
            }
            default:
                break;
            }
        } catch (Throwable t) {
            Log.w(TAG, "text " + id + " denied", t);
        }
        bump();
    }

    public void action(int id) {
        if (id == 1) unbindAll();
        bump();
    }

    public void scan(int sec) {
        if (sec == SEC_WIFI) wifiScan();
        else if (sec == SEC_BT) btScan();
        else if (sec == SEC_CTRL) toggleScan();
        else if (sec == SEC_ENV) bump();
    }

    public void reboot() {
        try {
            PowerManager pm = (PowerManager)
                    ctx.getSystemService(Context.POWER_SERVICE);
            if (pm != null) pm.reboot(null);
        } catch (Throwable t) {
            Log.w(TAG, "reboot denied", t);
        }
    }

    // ----------------------------------------------------- ctrl svc
    private int ctrlErrCode() {
        final int e = ctrlErr;
        return e != 0 ? e : ctrlPollErr;
    }

    // derive one slot's display phase from the explicit lifecycle only;
    // the raw link state is left untouched
    private void applyCtrlPhase(CtrlSlot n) {
        final int err = ctrlErrCode();
        if (!ctrlBound) n.phase = SCP_BINDING;
        else if (!ctrlReady) n.phase = SCP_STARTING;
        else if (n.state == 1)
            n.phase = n.input ? SCP_INPUT : SCP_CONNECTED;
        else if (n.state == 2) n.phase = SCP_DETECTED;
        else if (ctrlScanActive) n.phase = SCP_SCANNING;
        else if (ctrlScanReq) n.phase = SCP_SCAN_REQ;
        else if (err != 0) n.phase = SCP_FAILED;
        else if (ctrlTimedOut) n.phase = SCP_TIMEOUT;
        else if (ctrlCancelled) n.phase = SCP_CANCELLED;
        else n.phase = SCP_IDLE;
        n.err = err;
    }

    private void refreshCtrlPhases() {
        synchronized (ctrl) {
            for (CtrlSlot c : ctrl) applyCtrlPhase(c);
        }
    }

    private void resetCtrlSlots() {
        synchronized (ctrl) {
            for (CtrlSlot c : ctrl) {
                c.state = 0;
                c.batt = -1;
                c.chg = false;
                c.input = false;
                c.mac = "";
                c.serial = "";
                applyCtrlPhase(c);
            }
        }
    }

    private void pollCtrl() {
        final CtrlSlot[] next = new CtrlSlot[ctrl.length];
        synchronized (ctrl) {
            for (int i = 0; i < ctrl.length; ++i) next[i] = copy(ctrl[i]);
        }
        final int perr = ctrlLink.poll(next);
        ctrlBound = ctrlLink.bound();
        ctrlReady = ctrlLink.ready();
        ctrlPollErr = perr;
        if (perr == 0 && ctrlBound && ctrlReady &&
            next.length > 1 && next[0].state == 1 && next[1].state == 1) {
            // both links connected: the scan window is over (no stop
            // command is sent, matching R13's local close)
            ctrlScanReq = false;
            ctrlScanActive = false;
            ctrlTimedOut = false;
            ctrlCancelled = false;
            ctrlErr = 0;
            pendingScan = false;
            main.removeCallbacks(ctrlScanTimeout);
        }
        boolean dirty = false;
        synchronized (ctrl) {
            for (int i = 0; i < ctrl.length; ++i) {
                CtrlSlot n = next[i];
                applyCtrlPhase(n);
                if (!sameCtrl(ctrl[i], n)) dirty = true;
                copyInto(ctrl[i], n);
            }
        }
        if (dirty) bump();
    }

    private static void copyInto(CtrlSlot dst, CtrlSlot src) {
        dst.state = src.state; dst.phase = src.phase; dst.err = src.err;
        dst.batt = src.batt; dst.chg = src.chg; dst.input = src.input;
        dst.mac = src.mac; dst.serial = src.serial;
    }

    private static boolean sameCtrl(CtrlSlot a, CtrlSlot b) {
        return a.state == b.state && a.phase == b.phase &&
                a.err == b.err && a.batt == b.batt && a.chg == b.chg &&
                a.input == b.input && eqStr(a.mac, b.mac) &&
                eqStr(a.serial, b.serial);
    }

    private static boolean eqStr(String a, String b) {
        return a == null ? b == null : a.equals(b);
    }

    public void toggleScan() { ctrlScan(!ctrlScanReq && !ctrlScanActive); }

    // drives the scan state through the link's async bind: when the
    // service is not up yet the pending flag lets the attach listener
    // run it the moment the binder lands. Every request is explicit:
    // requested now, active only when the service confirms it.
    public void ctrlScan(final boolean on) {
        if (on) {
            if (ctrlScanReq || ctrlScanActive) return;
            ctrlScanReq = true;
            ctrlScanActive = false;
            ctrlCancelled = false;
            ctrlTimedOut = false;
            ctrlErr = 0;
            ctrlPollErr = 0;
            armCtrlScanTimeout();
            if (ctrlLink.bound()) {
                pendingScan = false;
                refreshCtrlPhases();
                bump();
                work.post(new Runnable() {
                    @Override public void run() {
                        ctrlLink.setPairing(true);
                    }
                });
            } else {
                pendingScan = true;
                refreshCtrlPhases();
                bump();
                work.post(new Runnable() {
                    @Override public void run() {
                        ctrlLink.attach(ctrlListener);
                    }
                });
            }
            return;
        }
        if (!ctrlScanReq && !ctrlScanActive) return;
        ctrlScanReq = false;
        ctrlScanActive = false;
        ctrlCancelled = true;
        ctrlTimedOut = false;
        ctrlErr = 0;
        ctrlPollErr = 0;
        pendingScan = false;
        main.removeCallbacks(ctrlScanTimeout);
        refreshCtrlPhases();
        bump();
        work.post(new Runnable() {
            @Override public void run() { ctrlLink.setPairing(false); }
        });
    }

    public void ctrlTransact(int code, int arg) {
        if (ctrlLink.bound()) ctrlLink.debugTransact(code, arg);
    }

    public void ctrlUsbPair(String mac1, String mac2) {
        if (ctrlLink.bound()) ctrlLink.usbPair(mac1, mac2);
    }

    public void unbindAll() {
        ctrlScanReq = false;
        ctrlScanActive = false;
        ctrlCancelled = false;
        ctrlTimedOut = false;
        ctrlErr = 0;
        ctrlPollErr = 0;
        pendingScan = false;
        main.removeCallbacks(ctrlScanTimeout);
        refreshCtrlPhases();
        ctrlLink.unbindAll();
        bump();
    }
}
