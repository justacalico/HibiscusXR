#include "hand_render.h"

#include "../hud/engine.h"
#include "../input/hand_pose.h"
#include "../input/hand_state.h"

#include <GLES3/gl3.h>
#include <cstring>

// hands stay visually distinct from the controller tint
static const float kHandCol[2][3] = {
    {0.30f, 0.95f, 0.55f}, // left
    {0.35f, 0.65f, 1.00f}, // right
};

void drawHands(HudEngine* e, const Mat4& viewProj) {
    if (!e->hands.tracked[0] && !e->hands.tracked[1]) return;

    glUseProgram(e->sceneProg);
    const GLint aPos = glGetAttribLocation(e->sceneProg, "aPos");
    const GLint aCol = glGetAttribLocation(e->sceneProg, "aCol");
    const GLint uMVP = glGetUniformLocation(e->sceneProg, "uMVP");
    glEnableVertexAttribArray(aPos);
    glEnableVertexAttribArray(aCol);
    glEnable(GL_DEPTH_TEST);
    glLineWidth(3.0f);

    const Mat4 mvp = multiply(viewProj, identity());
    glUniformMatrix4fv(uMVP, 1, GL_FALSE, mvp.m);

    if (!e->handVbo) glGenBuffers(1, &e->handVbo);
    glBindBuffer(GL_ARRAY_BUFFER, e->handVbo);

    for (int w = 0; w < HAND_COUNT; ++w) {
        if (!e->hands.tracked[w]) continue;
        const float* col = kHandCol[w];

        // bones as line pairs, then joint points on top
        float lines[kHandBoneCount * 2 * 6];
        float pts[HAND_JOINT_COUNT * 6];
        for (int b = 0; b < kHandBoneCount; ++b) {
            for (int v = 0; v < 2; ++v) {
                const int j = kHandBones[b][v];
                memcpy(&lines[(b * 2 + v) * 6], e->hands.joints[w][j], 12);
                memcpy(&lines[(b * 2 + v) * 6 + 3], col, 12);
            }
        }
        for (int j = 0; j < HAND_JOINT_COUNT; ++j) {
            memcpy(&pts[j * 6], e->hands.joints[w][j], 12);
            memcpy(&pts[j * 6 + 3], col, 12);
        }

        glBufferData(GL_ARRAY_BUFFER, sizeof(lines), lines,
                     GL_DYNAMIC_DRAW);
        glVertexAttribPointer(aPos, 3, GL_FLOAT, GL_FALSE, 24, nullptr);
        glVertexAttribPointer(aCol, 3, GL_FLOAT, GL_FALSE, 24,
                              (const void*)12);
        glDrawArrays(GL_LINES, 0, kHandBoneCount * 2);

        glBufferData(GL_ARRAY_BUFFER, sizeof(pts), pts, GL_DYNAMIC_DRAW);
        glDrawArrays(GL_POINTS, 0, HAND_JOINT_COUNT);
    }

    glLineWidth(1.0f);
    glDisableVertexAttribArray(aPos);
    glDisableVertexAttribArray(aCol);
}
