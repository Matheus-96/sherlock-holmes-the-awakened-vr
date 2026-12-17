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

    {
        // camada 2D (#40): olho esquerdo do Quest 2 (L-49 R45 U48 D-50), 32 mm a esquerda, plano a 1,5 m
        const float t[4] = {std::tan(-49 * kDeg), std::tan(45 * kDeg), std::tan(48 * kDeg),
                            std::tan(-50 * kDeg)};
        const float off[3] = {-0.032f, 0, 0};
        const float dist = 1.5f, hx = std::tan(30 * kDeg), hy = hx * 0.75f;
        float sc[2], ct[2];
        HudPlane(t, off, dist, hx, hy, sc, ct);
        // um ponto do plano visto pelo olho: tangente -> NDC do olho
        auto ndcOf = [&](float x, float y, float out[2]) {
            const float tx = (x * hx * dist - off[0]) / (dist + off[2]);
            const float ty = (y * hy * dist - off[1]) / (dist + off[2]);
            out[0] = (2 * tx - (t[1] + t[0])) / (t[1] - t[0]);
            out[1] = (2 * ty - (t[2] + t[3])) / (t[2] - t[3]);
        };
        const float pts[3][2] = {{0, 0}, {1, -1}, {-0.5f, 0.8f}};
        for (const auto& p : pts) {
            float want[2], got[2] = {sc[0] * p[0] + ct[0], sc[1] * p[1] + ct[1]};
            ndcOf(p[0], p[1], want);
            Check("camada 2D no plano a frente da cabeca", got, want, 2);
        }
        // sem deslocamento e com o FOV simetrico, o centro fica no centro
        const float sym[4] = {-1, 1, 1, -1}, zero[3] = {0, 0, 0};
        HudPlane(sym, zero, dist, 1, 1, sc, ct);
        const float id[4] = {1, 1, 0, 0}, got[4] = {sc[0], sc[1], ct[0], ct[1]};
        Check("camada 2D sem olho deslocado e o proprio jogo", got, id, 4);
    }

    // andar: a direcao do passo gira como a vista (frente = -tras)
    Pose yawOnly;
    YawQuat(0.5f, yawOnly.q);
    Compose(game, yawOnly, out);
    float walkDir[3] = {-game[6], -game[7], -game[8]};
    const float view[3] = {-out[6], -out[7], -out[8]};
    TurnVector(walkDir, 0.5f);
    Check("andar vai para onde a vista aponta", walkDir, view, 3);
    float side[3] = {game[0], game[1], game[2]};
    TurnVector(side, 0.5f);
    Check("passo lateral gira junto", side, out, 3);

    // ponteiro no painel (#40)
    {
        Pose quad;
        quad.p[0] = 0, quad.p[1] = 1, quad.p[2] = -2;
        const float o[3] = {0, 1, 0}, ahead[3] = {0, 0, -1};
        float uv[2];
        const float center[2] = {0.5f, 0.5f};
        const bool hit = RayPanel(o, ahead, quad, false, 2, 2.4f, 1.8f, uv);
        Check("quad: raio reto acerta o centro", uv, center, hit ? 2 : 0);
        if (!hit) ++g_failed, std::printf("FALHOU quad sem acerto\n");
        // ponto alvo: canto de cima a direita (u 0.75, v 0.25) = x 0.6, y +0.45
        const float to[3] = {0.6f, 0.45f, -2};
        const float want[2] = {0.75f, 0.25f};
        RayPanel(o, to, quad, false, 2, 2.4f, 1.8f, uv);
        Check("quad: canto", uv, want, 2);
        const float back[3] = {0, 0, 1};
        if (RayPanel(o, back, quad, false, 2, 2.4f, 1.8f, uv)) ++g_failed, std::printf("FALHOU quad atras\n");
        // quad girado 90 graus (a frente em -X)
        Pose turned = quad;
        YawQuat(90 * kDeg, turned.q);
        turned.p[0] = -2, turned.p[2] = 0;
        const float left[3] = {-1, 0, 0};
        RayPanel(o, left, turned, false, 2, 2.4f, 1.8f, uv);
        Check("quad girado: centro", uv, center, 2);
        // cilindro: eixo em (0,1,0), raio 2; raio a 15 graus para a direita, do eixo
        Pose axis;
        axis.p[1] = 1;
        const float arc = 2.4f;  // largura do arco
        const float a15[3] = {std::sin(15 * kDeg), 0, -std::cos(15 * kDeg)};
        RayPanel(o, a15, axis, true, 2, arc, 1.8f, uv);
        const float wantCyl[2] = {0.5f + 15 * kDeg * 2 / arc, 0.5f};
        Check("cilindro: angulo vira u", uv, wantCyl, 2);
        // de um ponto fora do eixo (a mao 30 cm a direita e 20 cm abaixo), mirando no centro do arco
        const float hand[3] = {0.3f, 0.8f, 0}, toCenter[3] = {-0.3f, 0.2f, -2};
        RayPanel(hand, toCenter, axis, true, 2, arc, 1.8f, uv);
        Check("cilindro: mao fora do eixo acerta o centro", uv, center, 2);
    }

    std::printf(g_failed ? "%d falhas\n" : "ok\n", g_failed);
    return g_failed != 0;
}
