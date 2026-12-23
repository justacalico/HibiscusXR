#define _GNU_SOURCE

#include "pn2_calib.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int checks;
static int failures;

#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        failures++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

static void check_close(double got, double want) {
    checks++;
    if (fabs(got - want) > 1e-9) {
        failures++;
        printf("FAIL %s:%d: got %.12g want %.12g\n", __FILE__, __LINE__, got, want);
    }
}

static const char xml[] =
    "<SFConfig>\n"
    "  <Camera id=\"0\">\n"
    "    <Calibration size=\"640 400\" principal_point=\"321.5 199.25\" focal_length=\"201.5 202.5\" radial_distortion=\"0.1 0.2 0.3 0.4 0.5 0.6\" />\n"
    "  </Camera>\n"
    "  <Camera id=\"1\">\n"
    "    <Calibration size=\"640 400\" principal_point=\"322.5 198.25\" focal_length=\"203.5 204.5\" radial_distortion=\"0.4 0.3 0.2 0.1 0.0 0.0\" />\n"
    "    <Rig translation=\"0.06 0.001 -0.002\" rowMajorRotationMat=\"1 0 0 0 0 -1 0 1 0\" />\n"
    "  </Camera>\n"
    "  <Stateinit ombc=\"0.01 0.02 0.03\" tbc=\"0.1 0.2 0.3\" />\n"
    "</SFConfig>\n";

int main(int argc, char **argv) {
    if (argc > 1) {
        struct pn2_rig real;
        CHECK(pn2_calib_load(&real, argv[1]) == 0);
        CHECK(real.cam[0].width == 640);
        CHECK(real.cam[0].height == 400);
        check_close(real.cam[0].cx, 317.24615);
        check_close(real.cam[0].cy, 193.11517);
        check_close(real.cam[0].fx, 281.73862);
        check_close(real.cam[0].k[0], -0.0045746076);
        check_close(real.cam[0].k[3], -0.002549811);
        check_close(real.cam[1].cx, 325.47928);
        check_close(real.cam[1].fx, 282.79599);
        check_close(real.translation[0], -0.080548413);
        check_close(real.translation[1], -0.0012274092);
        check_close(real.translation[2], -7.0658512e-05);
        check_close(real.rotation[0][0], 0.99995261);
        check_close(real.rotation[0][1], -0.0061981697);
        check_close(real.rotation[1][1], 0.99994123);
        check_close(real.rotation[2][2], 0.99993271);
        check_close(real.cam_in_imu_rotvec[0], -2.2071528);
        check_close(real.cam_in_imu_rotvec[1], 2.2230101);
        check_close(real.cam_in_imu_rotvec[2], -0.035003662);
        check_close(real.cam_in_imu_pos[0], 0.0022199627);
        check_close(real.cam_in_imu_pos[1], 0.015305609);
        check_close(real.cam_in_imu_pos[2], 0.00076851097);
        printf("%d checks, %d failure(s)\n", checks, failures);
        return failures ? 1 : 0;
    }

    char path[] = "/tmp/pn2-calib-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd < 0) return 1;
    FILE *f = fdopen(fd, "wb");
    CHECK(f != NULL);
    if (f == NULL) return 1;
    fwrite(xml, 1, sizeof(xml) - 1, f);
    fclose(f);

    struct pn2_rig rig;
    CHECK(pn2_calib_load(&rig, path) == 0);
    CHECK(rig.cam[0].width == 640);
    CHECK(rig.cam[0].height == 400);
    check_close(rig.cam[0].cx, 321.5);
    check_close(rig.cam[0].cy, 199.25);
    check_close(rig.cam[0].fx, 201.5);
    check_close(rig.cam[0].fy, 202.5);
    check_close(rig.cam[0].k[0], 0.1);
    check_close(rig.cam[0].k[3], 0.4);
    check_close(rig.cam[1].cx, 322.5);
    check_close(rig.cam[1].fx, 203.5);
    check_close(rig.cam[1].k[0], 0.4);
    check_close(rig.cam[1].k[3], 0.1);
    check_close(rig.translation[0], 0.06);
    check_close(rig.translation[1], 0.001);
    check_close(rig.translation[2], -0.002);
    check_close(rig.rotation[0][0], 1.0);
    check_close(rig.rotation[1][1], 0.0);
    check_close(rig.rotation[1][2], -1.0);
    check_close(rig.rotation[2][1], 1.0);
    check_close(rig.cam_in_imu_rotvec[0], 0.01);
    check_close(rig.cam_in_imu_rotvec[1], 0.02);
    check_close(rig.cam_in_imu_rotvec[2], 0.03);
    check_close(rig.cam_in_imu_pos[0], 0.1);
    check_close(rig.cam_in_imu_pos[1], 0.2);
    check_close(rig.cam_in_imu_pos[2], 0.3);

    FILE *bad = fopen(path, "wb");
    fputs("<SFConfig></SFConfig>", bad);
    fclose(bad);
    CHECK(pn2_calib_load(&rig, path) != 0);
    CHECK(pn2_calib_load(&rig, "/tmp/pn2-calib-missing.xml") != 0);
    remove(path);

    printf("%d checks, %d failure(s)\n", checks, failures);
    return failures ? 1 : 0;
}
