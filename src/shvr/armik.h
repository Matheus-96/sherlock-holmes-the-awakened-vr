// IK de 2 ossos do braco do Sherlock (#41), sem jogo nem OpenXR: testada em tools/iktest.
//
// Matriz de osso (como em osso+0x154): 3 linhas = eixos locais X, Y, Z no espaco do modelo, depois a
// posicao. Ponto local p vai a p.x*X + p.y*Y + p.z*Z + pos. Observado no jogo (docs/07-corpo-ik.md):
// - o filho fica em +X local (upperarm -> forearm -> hand -> finger2);
// - o cotovelo gira em torno do Y local, que e o mesmo em upperarm e forearm, e o antebraco dobra
//   para +Z do braco;
// - na mao a palma fica em -Z local; o polegar em +Y na direita e em -Y na esquerda.
// Transform do ator (ator+0x1E8): mesmo formato; modelo X = frente, Y = cima, Z = direita.
#pragma once
#include <cmath>

#include "headmath.h"

namespace armik {

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
inline void Sub(const float a[3], const float b[3], float o[3]) {
    for (int i = 0; i < 3; ++i) o[i] = a[i] - b[i];
}
inline void Cross(const float a[3], const float b[3], float o[3]) {
    const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    for (int i = 0; i < 3; ++i) o[i] = r[i];
}
inline bool Norm(float a[3]) {
    const float l = Len(a);
    if (l < 1e-6f) return false;
    for (int i = 0; i < 3; ++i) a[i] /= l;
    return true;
}
// Parte de v perpendicular ao eixo unitario k.
inline void Perp(const float v[3], const float k[3], float o[3]) {
    const float d = Dot(v, k);
    for (int i = 0; i < 3; ++i) o[i] = v[i] - k[i] * d;
}
// Angulo com sinal de a para b em torno do eixo unitario k (a e b perpendiculares a k).
inline float SignedAngle(const float a[3], const float b[3], const float k[3]) {
    float c[3];
    Cross(a, b, c);
    return std::atan2(Dot(c, k), Dot(a, b));
}

// Ponto e direcao do mundo do jogo para o espaco do modelo do ator (linhas unitarias).
inline void PointToModel(const float actor[12], const float w[3], float o[3]) {
    float d[3];
    Sub(w, actor + 9, d);
    for (int i = 0; i < 3; ++i) o[i] = Dot(d, actor + 3 * i);
}
inline void DirToModel(const float actor[12], const float v[3], float o[3]) {
    const float r[3] = {Dot(v, actor), Dot(v, actor + 3), Dot(v, actor + 6)};
    for (int i = 0; i < 3; ++i) o[i] = r[i];
}

// Alvo da mao (eixos X, Y, Z e posicao do pulso, no mesmo espaco do grip) a partir do grip do
// controle. Grip do OpenXR: -Z ao longo do cabo, para o lado do polegar; X perpendicular a palma (na
// direita a palma olha para -X). O cabo do Touch cruza a palma na diagonal: "pitch" gira os dedos de
// -Y (cabo perpendicular aos dedos) em direcao a -Z. offset em metros, nos eixos da mao: ao longo dos
// dedos, para o polegar, para o dorso.
inline void HandFromGrip(const headmath::Pose& grip, bool left, float pitch, const float offset[3],
                         float axes[9], float pos[3]) {
    const float ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0}, ez[3] = {0, 0, 1};
    float gx[3], gy[3], gz[3];
    headmath::Rotate(grip.q, ex, gx);
    headmath::Rotate(grip.q, ey, gy);
    headmath::Rotate(grip.q, ez, gz);
    const float c = std::cos(pitch), s = std::sin(pitch);
    float* X = axes;
    float* Y = axes + 3;
    float* Z = axes + 6;
    for (int i = 0; i < 3; ++i) {
        X[i] = -c * gy[i] - s * gz[i];
        Z[i] = left ? -gx[i] : gx[i];
    }
    Cross(Z, X, Y);
    const float thumb = left ? -1.0f : 1.0f;
    for (int i = 0; i < 3; ++i)
        pos[i] = grip.p[i] + X[i] * offset[0] + Y[i] * thumb * offset[1] + Z[i] * offset[2];
}

// Leva os eixos (9) de um espaco a outro: o mesmo que DirToModel nas tres linhas.
inline void AxesToModel(const float actor[12], const float in[9], float out[9]) {
    for (int r = 0; r < 3; ++r) DirToModel(actor, in + 3 * r, out + 3 * r);
}

// Filho rigido do osso "parent": refaz a matriz do filho para o osso que foi de oldParent a newParent.
// Os eixos dos pais sao usados normalizados (a escala do filho fica a dele).
// scale: o filho cresce junto (eixos e distancia ao pai), como o braco com Params::scale.
inline void Rebase(const float oldParent[12], const float newParent[12], const float child[12],
                   float out[12], float scale = 1) {
    float o[9], n[9];
    for (int r = 0; r < 3; ++r) {
        for (int i = 0; i < 3; ++i) {
            o[3 * r + i] = oldParent[3 * r + i];
            n[3 * r + i] = newParent[3 * r + i];
        }
        Norm(o + 3 * r);
        Norm(n + 3 * r);
    }
    float res[12];
    for (int r = 0; r < 4; ++r) {
        float v[3];
        if (r < 3) {
            for (int i = 0; i < 3; ++i) v[i] = child[3 * r + i];
        } else {
            Sub(child + 9, oldParent + 9, v);
        }
        const float c[3] = {Dot(v, o), Dot(v, o + 3), Dot(v, o + 6)};
        for (int i = 0; i < 3; ++i) {
            res[3 * r + i] = (c[0] * n[i] + c[1] * n[3 + i] + c[2] * n[6 + i]) * scale;
            if (r == 3) res[9 + i] += newParent[9 + i];
        }
    }
    for (int i = 0; i < 12; ++i) out[i] = res[i];
}

struct Params {
    float pole[3] = {0, -1, 0};  // para onde o cotovelo aponta (espaco do modelo)
    float twistShare = 0.5f;     // fracao do giro da mao (em torno do antebraco) que o antebraco leva
    float scale = 1;             // tamanho do braco e da mao (comprimentos e eixos); o ombro fica
};

// Resolve o braco: ombro (upper) fica; cotovelo pelo polo; pulso no alvo (ou o mais perto que o braco
// alcanca); mao com os eixos do alvo. Comprimentos e escala das linhas vem das matrizes de entrada,
// vezes Params::scale.
// Devolve false se as matrizes de entrada forem degeneradas (nada escrito). *reached = alvo alcancado.
inline bool Solve(const float upper[12], const float fore[12], const float hand[12], const float targetPos[3],
                  const float targetAxes[9], const Params& prm, float outUpper[12], float outFore[12],
                  float outHand[12], bool* reached) {
    const float* S = upper + 9;
    const float* E = fore + 9;
    const float* W = hand + 9;
    float se[3], ew[3], sw[3];
    Sub(E, S, se);
    Sub(W, E, ew);
    Sub(W, S, sw);
    if (!(prm.scale > 0.1f && prm.scale < 10)) return false;
    const float a = Len(se) * prm.scale, b = Len(ew) * prm.scale;
    if (a < 1e-3f || b < 1e-3f) return false;

    float n[3];
    Sub(targetPos, S, n);
    float d = Len(n);
    if (!Norm(n)) {
        for (int i = 0; i < 3; ++i) n[i] = sw[i];
        if (!Norm(n)) return false;
    }
    const float maxD = (a + b) * 0.999f, minD = std::fabs(a - b) + 0.01f;
    *reached = d <= maxD && d >= minD;
    if (d > maxD) d = maxD;
    if (d < minD) d = minD;

    // direcao do cotovelo, perpendicular a linha ombro-pulso
    float p[3];
    Perp(prm.pole, n, p);
    if (!Norm(p)) {
        Perp(se, n, p);
        if (!Norm(p)) {
            const float up[3] = {0, 1, 0};
            Perp(up, n, p);
            if (!Norm(p)) return false;
        }
    }
    float cosA = (a * a + d * d - b * b) / (2 * a * d);
    if (cosA > 1) cosA = 1;
    if (cosA < -1) cosA = -1;
    const float sinA = std::sqrt(1 - cosA * cosA);
    float e[3], w[3];
    for (int i = 0; i < 3; ++i) {
        e[i] = S[i] + n[i] * a * cosA + p[i] * a * sinA;
        w[i] = S[i] + n[i] * d;
    }

    // braco: X para o cotovelo; Z para onde o antebraco dobra; Y = eixo do cotovelo
    float xu[3], yu[3], zu[3], fw[3];
    Sub(e, S, xu);
    Norm(xu);
    Sub(w, e, fw);
    Perp(fw, xu, zu);
    if (!Norm(zu)) {
        for (int i = 0; i < 3; ++i) zu[i] = -p[i];
        Perp(zu, xu, zu);
        if (!Norm(zu)) return false;
    }
    Cross(zu, xu, yu);
    // antebraco: X para o pulso, mesmo eixo de cotovelo
    float xf[3], yf[3], zf[3];
    for (int i = 0; i < 3; ++i) {
        xf[i] = fw[i];
        yf[i] = yu[i];
    }
    Norm(xf);

    // alvo da mao ortonormal (X manda, depois Z)
    float hx[3], hy[3], hz[3];
    for (int i = 0; i < 3; ++i) {
        hx[i] = targetAxes[i];
        hz[i] = targetAxes[6 + i];
    }
    if (!Norm(hx)) return false;
    Perp(hz, hx, hz);
    if (!Norm(hz)) return false;
    Cross(hz, hx, hy);

    // parte do giro da mao em torno do antebraco vai para o antebraco. Referencia: o giro que a
    // animacao ja tem entre antebraco e mao.
    if (prm.twistShare != 0) {
        float oxf[3], oyf[3], ohy[3], a0[3], a1[3];
        for (int i = 0; i < 3; ++i) {
            oxf[i] = ew[i];
            oyf[i] = fore[3 + i];
            ohy[i] = hand[3 + i];
        }
        Norm(oxf);
        Perp(oyf, oxf, oyf);
        Perp(ohy, oxf, a0);
        Perp(hy, xf, a1);
        if (Norm(oyf) && Norm(a0) && Norm(a1)) {
            float yfp[3];
            Perp(yf, xf, yfp);
            Norm(yfp);
            const float before = SignedAngle(oyf, a0, oxf);
            float delta = SignedAngle(yfp, a1, xf) - before;
            while (delta > 3.14159265f) delta -= 6.2831853f;
            while (delta < -3.14159265f) delta += 6.2831853f;
            const float t = delta * prm.twistShare, c = std::cos(t), s = std::sin(t);
            float kxv[3];
            Cross(xf, yfp, kxv);
            for (int i = 0; i < 3; ++i) yf[i] = yfp[i] * c + kxv[i] * s;
        }
    }
    Cross(xf, yf, zf);

    // escreve, com o comprimento original de cada linha
    const float* in[3] = {upper, fore, hand};
    float* out[3] = {outUpper, outFore, outHand};
    const float* axes[3][3] = {{xu, yu, zu}, {xf, yf, zf}, {hx, hy, hz}};
    const float* pos[3] = {S, e, w};
    float res[3][12];
    for (int k = 0; k < 3; ++k) {
        for (int r = 0; r < 3; ++r) {
            const float l = Len(in[k] + 3 * r) * prm.scale;
            for (int i = 0; i < 3; ++i) res[k][3 * r + i] = axes[k][r][i] * l;
        }
        for (int i = 0; i < 3; ++i) res[k][9 + i] = pos[k][i];
    }
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 12; ++i) out[k][i] = res[k][i];
    return true;
}

// ---------------------------------------------------------------- corpo segue a cabeca (6DoF)
// A camera e as maos somam a pose do headset (headmath::Compose, head::HandPose), mas o ator so anda
// pelo analogico. Para o corpo ir junto, todos os ossos recebem um transform rigido no espaco do
// modelo: m' = m.x*c0 + m.y*c1 + m.z*c2 + t (pontos; direcoes sem t).
struct Rigid {
    float c[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // imagens dos eixos X, Y, Z do modelo
    float t[3] = {0, 0, 0};
};
inline void RigidDir(const Rigid& r, const float v[3], float o[3]) {
    float res[3];
    for (int i = 0; i < 3; ++i) res[i] = v[0] * r.c[i] + v[1] * r.c[3 + i] + v[2] * r.c[6 + i];
    for (int i = 0; i < 3; ++i) o[i] = res[i];
}
// Matriz de osso (3 linhas de eixos e a posicao).
inline void RigidBone(const Rigid& r, const float in[12], float out[12]) {
    float res[12];
    for (int k = 0; k < 4; ++k) RigidDir(r, in + 3 * k, res + 3 * k);
    for (int i = 0; i < 3; ++i) res[9 + i] += r.t[i];
    for (int i = 0; i < 12; ++i) out[i] = res[i];
}

inline float WrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
// Yaw do tronco atras do yaw da cabeca: so gira quando a cabeca passa de "dead" radianos dele.
inline float FollowYaw(float body, float head, float dead) {
    const float d = WrapPi(head - body);
    if (d > dead) body += d - dead;
    if (d < -dead) body += d + dead;
    return WrapPi(body);
}

// Transform do corpo para o quadro.
// - actor: ator+0x1E8 (linhas unitarias: frente, cima, direita; posicao).
// - game: transform do jogo sem a cabeca (direita, cima, tras, posicao), a camera em 1a pessoa.
// - rel: cabeca relativa ao recentrar (como em Compose). neck: pescoco no espaco da cabeca (m); com
//   ele, inclinar so a cabeca nao leva o corpo. 0 = a propria camera.
// - height: false = o corpo so anda no plano do chao.
// - bodyYaw: giro do tronco em relacao ao yaw do jogo (rad), em torno do pescoco.
// No mundo: w' = P + T + giro(w - P), P = pescoco em repouso, T = quanto o pescoco andou.
inline void BodyFollow(const float actor[12], const float game[12], const headmath::Pose& rel,
                       const float neck[3], bool height, float bodyYaw, Rigid* out) {
    float qg[4], qb[4];
    headmath::YawQuat(headmath::YawOfRight(game), qg);
    headmath::YawQuat(bodyYaw, qb);
    float rest[3], now[3], nowW[3], T[3], P[3];
    headmath::Rotate(qg, neck, rest);
    headmath::Rotate(rel.q, neck, now);
    for (int i = 0; i < 3; ++i) now[i] += rel.p[i];
    headmath::Rotate(qg, now, nowW);
    Sub(nowW, rest, T);
    if (!height) T[1] = 0;
    for (int i = 0; i < 3; ++i) P[i] = game[9 + i] + rest[i];
    for (int k = 0; k < 3; ++k) {
        float d[3];
        headmath::Rotate(qb, actor + 3 * k, d);
        DirToModel(actor, d, out->c + 3 * k);
    }
    float v[3], w[3];
    Sub(actor + 9, P, v);
    headmath::Rotate(qb, v, v);
    for (int i = 0; i < 3; ++i) w[i] = P[i] + T[i] + v[i];
    PointToModel(actor, w, out->t);
}

}  // namespace armik
