// Shows how far the panel output is from the intended curve, with and without
// the correction, for both library behaviours.
#include <initializer_list>
#include <stdio.h>
#include "../src/panel_curve.h"
int main() {
  int bad = 0;
  for (int old = 1; old >= 0; old--) for (int b : {6, 16, 40, 64, 110, 160}) {
    PanelTiming t = {10, 120, 10000000, old ? 2 : 4, (bool)old};
    uint32_t w[16];
    planeWeights(t, b, w);
    uint8_t m[256];
    buildPanelCurve(t, b, m);
    auto light = [&](int v) { float L = v / 2.55f, y = L <= 8 ? L / 902.3f : powf((L + 16) / 116, 3); uint32_t n = (uint32_t)(y * 1023 + (old ? 0 : .5f)), s = 0; for (int p = 0; p < 10; p++) if (n >> p & 1) s += w[p]; return (float)s; };
    float peak = 0;
    for (int v = 0; v < 256; v++) if (light(v) > peak) peak = light(v);
    int dropsRaw = 0, dropsNew = 0, levels = 0; float eRaw = 0, eNew = 0;
    for (int v = 1; v < 256; v++) {
      float want = powf(v / 255.0f, 2.4f);
      dropsRaw += light(v) < light(v - 1); dropsNew += light(m[v]) < light(m[v - 1]); levels += light(m[v]) > light(m[v - 1]);
      eRaw = fmaxf(eRaw, fabsf(light(v) / peak - want)); eNew = fmaxf(eNew, fabsf(light(m[v]) / peak - want));
    }
    printf("%s brightness %3d: reversals %2d -> %d, worst error %.3f -> %.3f, %d distinct levels\n", old ? "3.0.x" : "3.1.x", b, dropsRaw, dropsNew, eRaw, eNew, levels);
    bad += dropsNew;
  }
  return bad != 0;
}
