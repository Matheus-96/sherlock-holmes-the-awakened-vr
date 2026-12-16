// Testa as contas de src/shvr/armik.h (#41). Sai com 0 se tudo bate.
#include "armik.h"

#include <cstdio>
#include <cstdlib>

using namespace armik;

static int g_failed = 0;
static const float kDeg = 0.01745329252f;

static void Check(const char* what, const float* got, const float* want, int n, float tol = 1e-4f) {
    for (int i = 0; i < n; ++i)
        if (std::fabs(got[i] - want[i]) > tol) {
            std::printf("FALHOU %s [%d]: %f != %f\n", what, i, got[i], want[i]);
            ++g_failed;
            return;
        }
}
static void CheckTrue(const char* what, bool ok) {
    if (!ok) {
        std::printf("FALHOU %s\n", what);
        ++g_failed;
    }
}

// Matriz de osso a partir de quaternion e posicao: linhas = eixos locais rodados.
static void FromQuat(const float q[4], const float p[3], float m[12]) {
    const float ax[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int r = 0; r < 3; ++r) headmath::Rotate(q, ax[r], m + 3 * r);
    for (int i = 0; i < 3; ++i) m[9 + i] = p[i];
}
static void AxisQuat(const float axis[3], float angle, float q[4]) {
    const float s = std::sin(angle / 2);
    for (int i = 0; i < 3; ++i) q[i] = axis[i] * s;
    q[3] = std::cos(angle / 2);
}

// Linhas ortonormais e direitas.
static bool Orthonormal(const float m[12]) {
    float c[3];
    Cross(m, m + 3, c);
    return std::fabs(Len(m) - 1) < 1e-4f && std::fabs(Len(m + 3) - 1) < 1e-4f && std::fabs(Len(m + 6) - 1) < 1e-4f &&
           std::fabs(Dot(m, m + 3)) < 1e-4f && std::fabs(c[0] - m[6]) < 1e-4f && std::fabs(c[1] - m[7]) < 1e-4f &&
           std::fabs(c[2] - m[8]) < 1e-4f;
}

static float Dist(const float a[3], const float b[3]) {
    float d[3];
    Sub(a, b, d);
    return Len(d);
}

int main() {
    // braco direito sintetico como o do jogo: braco pendendo, antebraco dobrado 60 graus em torno do Y
    // local do braco (para +Z do braco), mao girada em torno do X do antebraco.
    const float a = 0.239f, b = 0.256f;
    float qu[4], qf[4], qh[4], rot[4];
    const float axis0[3] = {0.3f, 0.2f, 0.93f};
    float n0[3] = {axis0[0], axis0[1], axis0[2]};
    Norm(n0);
    AxisQuat(n0, -100 * kDeg, qu);
    const float ly[3] = {0, 1, 0}, lx[3] = {1, 0, 0};
    AxisQuat(ly, -60 * kDeg, rot);
    headmath::Mul(qu, rot, qf);
    AxisQuat(lx, -94 * kDeg, rot);
    headmath::Mul(qf, rot, qh);
    float upper[12], fore[12], hand[12];
    const float S[3] = {-0.007f, 1.44f, 0.186f};
    FromQuat(qu, S, upper);
    float E[3], W[3];
    for (int i = 0; i < 3; ++i) E[i] = S[i] + upper[i] * a;
    FromQuat(qf, E, fore);
    for (int i = 0; i < 3; ++i) W[i] = E[i] + fore[i] * b;
    FromQuat(qh, W, hand);
    float zf[3] = {W[0] - E[0], W[1] - E[1], W[2] - E[2]};
    CheckTrue("sintetico: antebraco dobra para +Z do braco", Dot(zf, upper + 6) > 0);

    float ou[12], of[12], oh[12];
    bool reached = false;
    Params prm;
    Sub(E, S, prm.pole);  // polo = onde o cotovelo ja esta

    // 1. alvo = a propria mao: nada muda
    CheckTrue("identidade resolve", Solve(upper, fore, hand, W, hand, prm, ou, of, oh, &reached));
    CheckTrue("identidade alcanca", reached);
    Check("identidade braco", ou, upper, 12);
    Check("identidade antebraco", of, fore, 12);
    Check("identidade mao", oh, hand, 12);

    // 2. alvos alcancaveis: pulso no alvo, comprimentos mantidos, cotovelo do lado do polo, linhas
    // ortonormais, mesmo eixo de cotovelo sem giro
    prm.twistShare = 0;
    const float pole[3] = {-0.2f, -1, 0.4f};
    for (int i = 0; i < 3; ++i) prm.pole[i] = pole[i];
    std::srand(7);
    for (int k = 0; k < 200; ++k) {
        float t[3];
        float dir[3] = {std::rand() / (float)RAND_MAX - 0.5f, std::rand() / (float)RAND_MAX - 0.5f,
                        std::rand() / (float)RAND_MAX - 0.5f};
        Norm(dir);
        const float r = 0.05f + (a + b - 0.06f) * (std::rand() / (float)RAND_MAX);
        for (int i = 0; i < 3; ++i) t[i] = S[i] + dir[i] * r;
        float q[4];
        AxisQuat(dir, k * 0.37f, q);
        float tax[12];
        FromQuat(q, t, tax);
        if (!Solve(upper, fore, hand, t, tax, prm, ou, of, oh, &reached)) {
            CheckTrue("alcancavel resolve", false);
            break;
        }
        char what[64];
        std::snprintf(what, sizeof(what), "alcancavel %d pulso no alvo", k);
        Check(what, oh + 9, t, 3, 1e-3f);
        Check("ombro fica", ou + 9, S, 3);
        CheckTrue("comprimento do braco", std::fabs(Dist(of + 9, ou + 9) - a) < 1e-4f);
        CheckTrue("comprimento do antebraco", std::fabs(Dist(oh + 9, of + 9) - b) < 1e-4f);
        CheckTrue("X do braco aponta ao cotovelo", std::fabs(Dist(ou + 9, of + 9) - Dot(ou, of + 9) + Dot(ou, ou + 9)) < 1e-3f);
        CheckTrue("ortonormal", Orthonormal(ou) && Orthonormal(of) && Orthonormal(oh));
        Check("eixo do cotovelo comum", ou + 3, of + 3, 3);
        Check("mao com os eixos do alvo", oh, tax, 9, 1e-4f);
        float sw[3], se[3], pp[3];
        Sub(oh + 9, S, sw);
        Norm(sw);
        Sub(of + 9, S, se);
        Perp(prm.pole, sw, pp);
        CheckTrue("cotovelo do lado do polo", Dot(se, pp) >= -1e-5f);
        float fw[3];
        Sub(oh + 9, of + 9, fw);
        CheckTrue("antebraco dobra para +Z do braco", Dot(fw, ou + 6) >= -1e-5f);
        if (g_failed) break;
    }

    // 3. fora do alcance: braco esticado na direcao do alvo
    {
        const float t[3] = {S[0] + 2, S[1], S[2]};
        CheckTrue("longe resolve", Solve(upper, fore, hand, t, hand, prm, ou, of, oh, &reached));
        CheckTrue("longe nao alcanca", !reached);
        const float want[3] = {S[0] + (a + b) * 0.999f, S[1], S[2]};
        Check("longe: pulso na direcao do alvo", oh + 9, want, 3, 1e-4f);
    }

    // 4. giro do antebraco: mao girada 40 graus em torno do antebraco, com twistShare 1 o antebraco
    // gira 40 graus a mais que com 0
    {
        for (int i = 0; i < 3; ++i) prm.pole[i] = E[i] - S[i];
        float q[4], qt[4], tax[12];
        AxisQuat(lx, 40 * kDeg, rot);
        headmath::Mul(qh, rot, q);
        (void)qt;
        FromQuat(q, W, tax);
        float f0[12], f1[12], u[12], h[12];
        prm.twistShare = 0;
        Solve(upper, fore, hand, W, tax, prm, u, f0, h, &reached);
        prm.twistShare = 1;
        Solve(upper, fore, hand, W, tax, prm, u, f1, h, &reached);
        const float got = SignedAngle(f0 + 3, f1 + 3, f0) / kDeg;
        const float want = 40;
        Check("giro do antebraco", &got, &want, 1, 0.05f);
        prm.twistShare = 0.5f;
        Solve(upper, fore, hand, W, tax, prm, u, f1, h, &reached);
        const float half = SignedAngle(f0 + 3, f1 + 3, f0) / kDeg, wantHalf = 20;
        Check("giro do antebraco pela metade", &half, &wantHalf, 1, 0.05f);
    }

    // 5. dedos: Rebase com o mesmo pai nao muda; com pai movido, a relacao fica
    {
        float finger[12];
        float q[4];
        AxisQuat(ly, 0.3f, rot);
        headmath::Mul(qh, rot, q);
        float fp[3];
        for (int i = 0; i < 3; ++i) fp[i] = W[i] + hand[i] * 0.09f + hand[3 + i] * 0.01f;
        FromQuat(q, fp, finger);
        float out[12];
        Rebase(hand, hand, finger, out);
        Check("rebase mesmo pai", out, finger, 12);
        float moved[12], qm[4];
        AxisQuat(n0, 1.1f, rot);
        headmath::Mul(rot, qh, qm);
        const float mp[3] = {0.1f, 1.2f, 0.3f};
        FromQuat(qm, mp, moved);
        Rebase(hand, moved, finger, out);
        // posicao do dedo nos eixos do pai: a mesma antes e depois
        float d0[3], d1[3];
        Sub(finger + 9, hand + 9, d0);
        Sub(out + 9, moved + 9, d1);
        const float c0[3] = {Dot(d0, hand), Dot(d0, hand + 3), Dot(d0, hand + 6)};
        const float c1[3] = {Dot(d1, moved), Dot(d1, moved + 3), Dot(d1, moved + 6)};
        Check("rebase posicao relativa", c1, c0, 3);
        const float r0[3] = {Dot(finger, hand), Dot(finger, hand + 3), Dot(finger, hand + 6)};
        const float r1[3] = {Dot(out, moved), Dot(out, moved + 3), Dot(out, moved + 6)};
        Check("rebase eixo relativo", r1, r0, 3);
    }

    // 6. mao a partir do grip
    {
        headmath::Pose grip;  // identidade: cabo para -Z, Y para cima
        const float zero[3] = {0, 0, 0};
        float ax[9], pos[3];
        HandFromGrip(grip, false, 0, zero, ax, pos);
        const float rx[3] = {0, -1, 0}, ry[3] = {0, 0, -1}, rz[3] = {1, 0, 0};
        Check("direita: dedos para -Y do grip", ax, rx, 3);
        Check("direita: polegar (+Y) para o topo do cabo (-Z)", ax + 3, ry, 3);
        Check("direita: palma (-Z) para -X", ax + 6, rz, 3);
        HandFromGrip(grip, true, 0, zero, ax, pos);
        const float lyy[3] = {0, 0, 1}, lz[3] = {-1, 0, 0};
        Check("esquerda: polegar (-Y) para o topo do cabo", ax + 3, lyy, 3);
        Check("esquerda: palma (-Z) para +X", ax + 6, lz, 3);
        HandFromGrip(grip, false, 45 * kDeg, zero, ax, pos);
        const float fx[3] = {0, -0.70710678f, -0.70710678f};
        Check("pitch 45: dedos para a frente e para baixo", ax, fx, 3);
        const float off[3] = {-0.06f, 0.01f, 0.03f};
        grip.p[0] = 1;
        HandFromGrip(grip, false, 0, off, ax, pos);
        const float wantR[3] = {1 + 0.03f, 0.06f, -0.01f};
        Check("direita: deslocamento do pulso", pos, wantR, 3);
        HandFromGrip(grip, true, 0, off, ax, pos);
        const float wantL[3] = {1 - 0.03f, 0.06f, -0.01f};
        Check("esquerda: deslocamento do pulso", pos, wantL, 3);
    }

    // 7. escala: comprimentos e linhas crescem; o pulso continua no alvo; dedo cresce com a mao
    {
        Params big;
        big.scale = 1.2f;
        for (int i = 0; i < 3; ++i) big.pole[i] = E[i] - S[i];
        const float t[3] = {S[0] + 0.1f, S[1] - 0.3f, S[2] + 0.2f};
        CheckTrue("escala resolve", Solve(upper, fore, hand, t, hand, big, ou, of, oh, &reached));
        Check("escala: pulso no alvo", oh + 9, t, 3, 1e-3f);
        CheckTrue("escala: braco", std::fabs(Dist(of + 9, ou + 9) - a * 1.2f) < 1e-4f);
        CheckTrue("escala: antebraco", std::fabs(Dist(oh + 9, of + 9) - b * 1.2f) < 1e-4f);
        CheckTrue("escala: linhas", std::fabs(Len(ou) - 1.2f) < 1e-4f && std::fabs(Len(of + 3) - 1.2f) < 1e-4f &&
                                        std::fabs(Len(oh + 6) - 1.2f) < 1e-4f);
        float finger[12], out[12];
        for (int i = 0; i < 9; ++i) finger[i] = hand[i];
        for (int i = 0; i < 3; ++i) finger[9 + i] = W[i] + hand[i] * 0.09f;
        Rebase(hand, hand, finger, out, 1.2f);
        CheckTrue("escala: dedo mais longe", std::fabs(Dist(out + 9, hand + 9) - 0.09f * 1.2f) < 1e-4f);
        CheckTrue("escala: eixo do dedo", std::fabs(Len(out) - 1.2f) < 1e-4f);
    }

    // 8. ator: modelo X = frente; do mundo para o modelo e de volta
    {
        const float yaw = 84 * kDeg;
        const float actor[12] = {std::cos(yaw), 0, std::sin(yaw), 0, 1, 0, -std::sin(yaw), 0, std::cos(yaw), 5, -2, 7};
        const float m[3] = {0.3f, 1.4f, -0.2f};
        float w[3], back[3];
        for (int i = 0; i < 3; ++i) w[i] = actor[9 + i] + m[0] * actor[i] + m[1] * actor[3 + i] + m[2] * actor[6 + i];
        PointToModel(actor, w, back);
        Check("ator ida e volta", back, m, 3);
    }

    // 9. corpo segue a cabeca: ator e camera do jogo com o mesmo yaw, camera 1,70 m acima do ator
    {
        const float yaw = 37 * kDeg;
        float qg[4], right[3], up[3] = {0, 1, 0}, back[3];
        headmath::YawQuat(yaw, qg);
        const float ex[3] = {1, 0, 0}, ez[3] = {0, 0, 1};
        headmath::Rotate(qg, ex, right);
        headmath::Rotate(qg, ez, back);
        const float pos[3] = {-8.8f, -2.0f, 59.0f};
        float game[12], actor[12];
        for (int i = 0; i < 3; ++i) {
            game[i] = right[i], game[3 + i] = up[i], game[6 + i] = back[i];
            game[9 + i] = pos[i] + (i == 1 ? 1.70f : 0);
            actor[i] = -back[i], actor[3 + i] = up[i], actor[6 + i] = right[i], actor[9 + i] = pos[i];
        }
        const float zero[3] = {0, 0, 0}, neck[3] = {0, -0.10f, 0.08f};
        Rigid r;
        headmath::Pose rel;
        BodyFollow(actor, game, rel, neck, true, 0, &r);
        const Rigid id;
        Check("seguir: parado = identidade", r.c, id.c, 9);
        Check("seguir: parado sem deslocamento", r.t, id.t, 3);

        // um passo de 1 m para a frente (-Z da cabeca) e 0,3 m para a direita
        rel.p[0] = 0.3f, rel.p[2] = -1;
        BodyFollow(actor, game, rel, zero, true, 0, &r);
        const float step[3] = {1, 0, 0.3f};
        Check("seguir: passo vai a frente e a direita do modelo", r.t, step, 3);
        // agachar 0,5 m: com altura desce, sem altura fica
        rel.p[0] = rel.p[2] = 0, rel.p[1] = -0.5f;
        BodyFollow(actor, game, rel, zero, true, 0, &r);
        const float down[3] = {0, -0.5f, 0};
        Check("seguir: agachar desce", r.t, down, 3);
        BodyFollow(actor, game, rel, zero, false, 0, &r);
        Check("seguir: sem altura nao desce", r.t, zero, 3);

        // so a cabeca inclina 45 graus para baixo em torno do pescoco: o corpo fica
        const float xaxis[3] = {1, 0, 0};
        float pitch[4], turned[3];
        AxisQuat(xaxis, -45 * kDeg, pitch);
        headmath::Rotate(pitch, neck, turned);
        headmath::Pose bow;
        for (int i = 0; i < 4; ++i) bow.q[i] = pitch[i];
        for (int i = 0; i < 3; ++i) bow.p[i] = neck[i] - turned[i];
        BodyFollow(actor, game, bow, neck, true, 0, &r);
        Check("seguir: inclinar a cabeca nao leva o corpo", r.t, zero, 3, 1e-5f);
        BodyFollow(actor, game, bow, zero, true, 0, &r);
        CheckTrue("seguir: sem pescoco a camera leva o corpo", Len(r.t) > 0.05f);

        // tronco girado 90 graus para a esquerda (yaw positivo): o ombro direito vai para a frente
        BodyFollow(actor, game, headmath::Pose{}, zero, true, 90 * kDeg, &r);
        const float shoulder[3] = {0, 1.449f, 0.184f}, wantShoulder[3] = {0.184f, 1.449f, 0};
        float got[3];
        RigidDir(r, shoulder, got);
        for (int i = 0; i < 3; ++i) got[i] += r.t[i];
        Check("seguir: giro leva o ombro direito para a frente", got, wantShoulder, 3, 1e-4f);
        float bone[12], moved[12];
        FromQuat(qg, shoulder, bone);
        RigidBone(r, bone, moved);
        CheckTrue("seguir: osso girado continua ortonormal", Orthonormal(moved));
    }

    // 10. zona morta do giro do tronco
    {
        float b = FollowYaw(0, 50 * kDeg, 30 * kDeg);
        float want = 20 * kDeg;
        Check("giro: passa da zona morta", &b, &want, 1);
        b = FollowYaw(20 * kDeg, 40 * kDeg, 30 * kDeg);
        Check("giro: dentro da zona morta fica", &b, &want, 1);
        b = FollowYaw(20 * kDeg, -30 * kDeg, 30 * kDeg);
        want = 0;
        Check("giro: para o outro lado", &b, &want, 1, 1e-5f);
        b = FollowYaw(170 * kDeg, -170 * kDeg, 0);
        want = -170 * kDeg;
        Check("giro: atravessa 180", &b, &want, 1);
    }

    if (!g_failed) std::printf("iktest: tudo certo\n");
    return g_failed != 0;
}
