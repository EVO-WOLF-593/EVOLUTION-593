// EVOLUTION-593: dibujo con bordes de todas las inclinaciones, como lo pinta un juego sin suavizado y su imagen perfecta.
//   escena_bordes crear sin.rgba perfecta.rgba      escena_bordes medir imagen.rgba perfecta.rgba
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include <algorithm>
constexpr int W = 960, H = 540, K = 8;
using Px = unsigned char[4];
static std::vector<unsigned char> load(const char* n) { std::vector<unsigned char> v(W * H * 4); FILE* f; fopen_s(&f, n, "rb"); fread(v.data(), 1, v.size(), f); fclose(f); return v; }
static void save(const char* n, const std::vector<unsigned char>& v) { FILE* f; fopen_s(&f, n, "wb"); fwrite(v.data(), 1, v.size(), f); fclose(f); }
int main(int, char** a)
{
    if (!strcmp(a[1], "medir"))
    {
        auto x = load(a[2]), y = load(a[3]); double s = 0;
        for (size_t i = 0; i < x.size(); i++) if (i % 4 != 3) s += (x[i] - y[i]) * double(x[i] - y[i]);
        printf("%.2f dB\n", 10 * log10(255. * 255 / (s / (3. * W * H)))); return 0;
    }
    std::mt19937 g(3); auto u = [&](double p, double q) { return p + (q - p) * (g() / 4294967296.0); };
    std::vector<unsigned char> big(size_t(W) * K * H * K * 3);
    for (size_t i = 0; i < big.size(); i += 3) big[i] = 150, big[i + 1] = 175, big[i + 2] = 200;
    auto shape = [&](double x, double y, double ang, double x0, double x1, double y0, double y1, bool round) {
        const int c[3] { (int) u(10, 240), (int) u(10, 240), (int) u(10, 240) };
        const double r = std::hypot(std::max(fabs(x0), fabs(x1)), std::max(fabs(y0), fabs(y1))), cs = cos(ang), sn = sin(ang);
        for (int j = std::max(0., (y - r) * K); j < std::min<double>(H * K, (y + r) * K); j++)
            for (int i = std::max(0., (x - r) * K); i < std::min<double>(W * K, (x + r) * K); i++)
            {
                const double dx = (i + .5) / K - x, dy = (j + .5) / K - y, p = dx * cs + dy * sn, q = -dx * sn + dy * cs;
                if (round ? p * p + q * q < x1 * x1 : (p > x0 && p < x1 && q > y0 && q < y1))
                    for (int k = 0; k < 3; k++) big[(size_t(j) * W * K + i) * 3 + k] = c[k];
            } };
    for (int i = 0; i < 14; i++) { double w = u(15, 55), h = u(20, 80); shape(u(0, W), u(60, H), u(-.5, .5), -w, w, -h, h, false); }
    const double angles[] { .03, .08, .2, .5, .8, 1.2, 1.5 };
    for (int i = 0; i < 28; i++) { double t = u(1, 2.5); shape(u(0, W * .8), u(0, H), angles[i % 7] + u(-.02, .02), 0, u(80, 300), -t, t, false); }
    for (int i = 0; i < 10; i++) { double r = u(6, 50); shape(u(0, W), u(0, H), 0, -r, r, -r, r, true); }
    for (int i = 0; i < 12; i++) shape(420 + i * 9, 270, 0, 0, i % 3 == 2 ? 6 : 2, 0, i % 2 ? 12 : 8, false); // como letras
    std::vector<unsigned char> none(W * H * 4, 255), ref(W * H * 4, 255);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 3; k++)
    {
        double s = 0;
        for (int j = 0; j < K; j++) for (int i = 0; i < K; i++) { double v = big[(size_t(y * K + j) * W * K + x * K + i) * 3 + k]; s += v * v; }
        none[(y * W + x) * 4 + k] = big[(size_t(y * K + K / 2) * W * K + x * K + K / 2) * 3 + k];
        ref[(y * W + x) * 4 + k] = (unsigned char) (sqrt(s / (K * K)) + .5);
    }
    save(a[2], none), save(a[3], ref);
}
