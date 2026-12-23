#include "hand.h"

#include "hand_pose.h"
#include "hand_state.h"
#include "input_state.h"
#include "keys.h"
#include "../common/log.h"
#include "../hud/engine.h"

#include <errno.h>
#include <cstring>

constexpr long long kHandRetryMs = 2000;

void handTick(HudEngine* e, const Mat4& head, long long nowMs) {
    if (!e->handOpen) {
        if (nowMs >= e->handRetryMs) {
            e->handRetryMs = nowMs + kHandRetryMs;
            if (hand_share_open(&e->handMem, HAND_SHARE_PATH) == 0) {
                e->handOpen = true;
                LOGI("hand sharemem mapped");
            } else if (!e->handLogged) {
                e->handLogged = true;
                LOGE("hand sharemem open failed errno=%d", errno);
            }
        }
        return;
    }

    hand_snapshot snap{};
    if (hand_share_read(&e->handMem, &snap) != 0) {
        hand_share_close(&e->handMem);
        e->handOpen = false;
        e->hands.tracked[0] = e->hands.tracked[1] = false;
        return;
    }

    const bool was[HAND_COUNT] = {e->hands.tracked[0], e->hands.tracked[1]};
    handFrameTick(snap, head, hmdInput(e->input), nowMs, &e->hands);
    for (int w = 0; w < HAND_COUNT; ++w) {
        if (e->hands.tracked[w] != was[w])
            LOGI("hand %d %s", w, e->hands.tracked[w] ? "tracked" : "lost");
        const int edge = e->hands.pinchEvent[w];
        if (edge >= 0)
            e->ctrlEv.push_back({kKeyEnter, edge == 1 ? 1 : 0});
    }
}
