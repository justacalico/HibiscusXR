package gitlab.neosalsa.hud;

import android.content.Context;

/*
 * The controller-link backend behind the settings card's Controllers
 * section and the render loop's keep-alive poke. Shared code only ever
 * sees this interface: detect() resolves whatever link service the
 * device's image ships and hands back that backend, or a no-op when the
 * image has none - the card then just shows two idle slots and the poke
 * silently does nothing.
 */
interface CtrlService {
    // link lifecycle events the listener receives in addition to the
    // generic onChange(): binder bound/down, callback thread ready, a
    // failed operation and the service's own callback pushes
    int EV_BOUND = 1, EV_DOWN = 2, EV_FAIL = 3, EV_READY = 4;
    int EV_CB_CONNECT = 5, EV_CB_STATUS = 6, EV_CB_UNBIND = 7,
            EV_CB_THREAD = 8;

    interface Listener {
        void onChange();
        // event is one of EV_*; a/b carry the callback or error code.
        // Runs on the main thread, like onChange().
        default void onLinkEvent(int event, int a, int b) {}
    }

    static CtrlService detect(Context ctx) {
        CtrlService s = CvLink.probe(ctx);
        return s != null ? s : new NullCtrlService();
    }

    // bind to the link service; l fires on the main thread whenever
    // link state a snapshot shows may have changed
    void attach(Listener l);
    void detach();
    boolean bound();
    // true once the service's callback/SPI worker has pushed at least
    // one frame after this bind
    default boolean ready() { return false; }
    // reads the live link fields into slots; returns 0 on success or
    // the failed transaction code (a failed read must not look like a
    // disconnected controller)
    int poll(SettingsState.CtrlSlot[] slots);
    void setPairing(boolean on);
    void unbindAll();
    void poke();
    default void debugTransact(int code, int arg) {}
    default void usbPair(String mac1, String mac2) {}
}
