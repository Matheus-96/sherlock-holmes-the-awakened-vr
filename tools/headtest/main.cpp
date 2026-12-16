// Testa as contas de src/shvr/headmath.h (#38). Sai com 0 se tudo bate.
#include "headmath.h"
#include <cstdio>

using namespace headmath;

static int g_failed = 0;
static const float kDeg = 0.01745329252f;

static void Check(const char* what, const float* got, const float* want, int n) {
    for (int i = 0; i < n; ++i)
        if (std::fabs(got[i] - want[i]) > 1e-4f) {
            std::printf("FALHOU %s [%d]: %f != %f\n", what, i, got[i], want[i]);
            ++g_failed;
            return;
        }
}

int main() {
    // camera do jogo olhando para -Z, em (1, 2, 3)
    const float game[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 3};
    float out[12];

    Compose(game, Pose{}, out);
    Check("cabeca no centro nao muda nada", out, game, 12);

    // yaw de 90 graus do jogo: direita = -Z, tras = +X
    const float turned[12] = {0, 0, -1, 0, 1, 0, 1, 0, 0, 1, 2, 3};
    Compose(turned, Pose{}, out);
    Check("yaw do jogo preservado", out, turned, 12);

    // pitch do jogo (mouse) e descartado
    const float c = std::cos(30 * kDeg), s = std::sin(30 * kDeg);
    const float pitched[12] = {1, 0, 0, 0, c, s, 0, -s, c, 1, 2, 3};
    Compose(pitched, Pose{}, out);
    Check("pitch do jogo descartado", out, game, 12);

    // cabeca 90 graus a esquerda com o jogo virado 90: olha para +Z
    Pose left;
    YawQuat(90 * kDeg, left.q);
    Compose(turned, left, out);
    const float back[3] = {0, 0, -1};
    Check("yaw soma", out + 6, back, 3);

    // cabeca olhando 30 graus para cima: a frente sobe
    Pose up;
    up.q[0] = std::sin(15 * kDeg);
    up.q[3] = std::cos(15 * kDeg);
    Compose(game, up, out);
    const float backUp[3] = {0, -s, c};
    Check("pitch da cabeca", out + 6, backUp, 3);

    // 1 m para a frente da cabeca vira 1 m para a frente do jogo
    Pose step;
    step.p[2] = -1;
    Compose(turned, step, out);
    const float pos[3] = {0, 2, 3};
    Check("posicao segue o yaw do jogo", out + 9, pos, 3);

    // recentrar: a pose da referencia vira identidade, e andar para a frente dela vira -Z
    Pose head;
    YawQuat(90 * kDeg, head.q);
    head.p[0] = 5;
    head.p[1] = 1.6f;
    const float ref[3] = {5, 1.6f, 0};
    const float yaw = YawOfQuat(head.q);
    Pose rel = Relative(head, yaw, ref);
    const float id[4] = {0, 0, 0, 1}, zero[3] = {0, 0, 0}, fwd[3] = {0, 0, -1};
    Check("recentrar zera a rotacao", rel.q, id, 4);
    Check("recentrar zera a posicao", rel.p, zero, 3);
    head.p[0] = 4;  // olhando para -X, 1 m a frente
    rel = Relative(head, yaw, ref);
    Check("frente da referencia", rel.p, fwd, 3);

    // projecao do jogo medida em gameplay (cam+0x19C): 73 x 45,2 graus, near 0,1
    float proj[16] = {1.35142f, 0, 0, 0, 0, 2.40253f, 0, 0, 0, 0, -1.00007f, -1, 0, 0, -0.100007f, 0};
    const float tl = std::tan(-52 * kDeg), tr = std::tan(42 * kDeg);
    const float tu = std::tan(44 * kDeg), td = std::tan(-50 * kDeg);
    EyeProjection(proj, tl, tr, tu, td);
    // um ponto em cada borda do FOV, a 2 m, tem de cair em -1 ou 1 da tela
    const float edges[4][2] = {{tl, 0}, {tr, 0}, {0, tu}, {0, td}};
    const float ndc[4] = {-1, 1, 1, -1};
    for (int e = 0; e < 4; ++e) {
        const float v[4] = {2 * edges[e][0], 2 * edges[e][1], -2, 1};
        float clip[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) clip[i] += v[j] * proj[4 * j + i];
        const float got = clip[e / 2] / clip[3];
        Check("borda do FOV do olho", &got, &ndc[e], 1);
    }

    // olho dentro da cabeca virada: o deslocamento lateral acompanha o yaw dela e o do jogo
    Pose eye;
    eye.p[0] = 0.032f;
    Pose quarter;
    YawQuat(90 * kDeg, quarter.q);
    quarter.p[1] = 1.6f;
    const Pose placed = Chain(quarter, eye);
    const float placedAt[3] = {0, 1.6f, -0.032f};
    Check("olho dentro da cabeca", placed.p, placedAt, 3);
    Compose(turned, eye, out);
    const float eyeAt[3] = {1, 2, 2.968f};  // direita do jogo virado 90 e -Z
    Check("olho a direita no mundo", out + 9, eyeAt, 3);

    // o frustum alargado (formula de 0x4F30E0: cotH = 1/tan(fov/2), cotV = cotH * aspecto, com
    // aspecto = largura/altura do video) contem as quatro bordas dos dois olhos
    const float eyes[2][4] = {
        {std::tan(-49 * kDeg), std::tan(45 * kDeg), std::tan(48 * kDeg), std::tan(-50 * kDeg)},
        {std::tan(-45 * kDeg), std::tan(49 * kDeg), std::tan(48 * kDeg), std::tan(-50 * kDeg)}};
    float coverH, coverV;
    Cover(eyes[0], eyes[1], &coverH, &coverV);
    const float fovDeg = 2 * std::atan(coverH) / kDeg;
    const float cotH = 1 / std::tan(fovDeg * kDeg / 2), cotV = cotH * (coverH / coverV);
    for (const float* e : eyes)
        for (int i = 0; i < 4; ++i)
            if (std::fabs(e[i]) * (i < 2 ? cotH : cotV) > 1.0001f) {
                std::printf("FALHOU borda %d fora do frustum\n", i);
                ++g_failed;
            }
    const float want[2] = {std::tan(49 * kDeg), std::tan(50 * kDeg)}, got[2] = {coverH, coverV};
    Check("frustum justo", got, want, 2);

    std::printf(g_failed ? "%d falhas\n" : "ok\n", g_failed);
    // andar: a base gira com a cabeca, a posicao fica; com o jogo nivelado e o mesmo que a vista
    float walk[12];
    Pose yawOnly;
    YawQuat(0.5f, yawOnly.q);
    Compose(game, yawOnly, out);
    for (int i = 0; i < 12; ++i) walk[i] = game[i];
    TurnBasis(walk, 0.5f);
    Check("andar vira como a vista", walk, out, 9);
    Check("andar nao move", walk + 9, game + 9, 3);
    // com pitch do mouse a inclinacao do jogo fica e so o yaw soma
    float tilted[12];
    for (int i = 0; i < 12; ++i) tilted[i] = game[i];
    const float cp = std::cos(0.4f), sp = std::sin(0.4f);
    const float tilt[9] = {1, 0, 0, 0, cp, sp, 0, -sp, cp};
    for (int i = 0; i < 9; ++i) tilted[i] = tilt[i];
    TurnBasis(tilted, 0.5f);
    const float back2[3] = {cp * std::sin(0.5f), -sp, cp * std::cos(0.5f)};
    Check("andar com pitch soma so o yaw", tilted + 6, back2, 3);

    return g_failed != 0;
}
