// Contas da vista pela cabeca (#38), sem jogo nem OpenXR: testadas em tools/headtest.
// Jogo e OpenXR usam a mesma convencao: mao direita, Y para cima, -Z para a frente, metros.
#pragma once
#include <cmath>

namespace headmath {

struct Pose {
    float q[4] = {0, 0, 0, 1};  // x y z w
    float p[3] = {0, 0, 0};
};

inline void Mul(const float a[4], const float b[4], float out[4]) {
    const float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
                        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
                        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    for (int i = 0; i < 4; ++i) out[i] = r[i];
}

inline void Rotate(const float q[4], const float v[3], float out[3]) {
    const float t[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]),
                        2 * (q[0] * v[1] - q[1] * v[0])};
    const float r[3] = {v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1],
                        v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2],
                        v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0]};
    for (int i = 0; i < 3; ++i) out[i] = r[i];
}

inline void YawQuat(float yaw, float q[4]) {
    q[0] = q[2] = 0;
    q[1] = std::sin(yaw / 2);
    q[3] = std::cos(yaw / 2);
}

// Yaw a partir do vetor "direita": continua definido olhando para cima ou para baixo.
inline float YawOfRight(const float right[3]) { return std::atan2(-right[2], right[0]); }

inline float YawOfQuat(const float q[4]) {
    const float x[3] = {1, 0, 0};
    float right[3];
    Rotate(q, x, right);
    return YawOfRight(right);
}

// Pose da cabeca relativa a referencia do recentrar (so o yaw e a posicao dela contam).
inline Pose Relative(const Pose& head, float refYaw, const float refPos[3]) {
    float inv[4];
    YawQuat(-refYaw, inv);
    Pose out;
    Mul(inv, head.q, out.q);
    const float d[3] = {head.p[0] - refPos[0], head.p[1] - refPos[1], head.p[2] - refPos[2]};
    Rotate(inv, d, out.p);
    return out;
}

// Transform do jogo (3x4: direita, cima, tras, posicao) + cabeca relativa. Do jogo sobram o yaw e
// a posicao: pitch e roll passam a ser so da cabeca.
inline void Compose(const float game[12], const Pose& rel, float out[12]) {
    float yaw[4], q[4], offset[3];
    YawQuat(YawOfRight(game), yaw);
    Mul(yaw, rel.q, q);
    Rotate(yaw, rel.p, offset);
    const float axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float m[12];
    for (int i = 0; i < 3; ++i) {
        Rotate(q, axes[i], m + 3 * i);
        m[9 + i] = game[9 + i] + offset[i];
    }
    for (int i = 0; i < 12; ++i) out[i] = m[i];
}

// Gira um vetor do mundo em torno do Y. E a direcao do passo do andar.
inline void TurnVector(float v[3], float yaw) {
    float q[4];
    YawQuat(yaw, q);
    Rotate(q, v, v);
}

// Pose "child" expressa dentro de "parent" (olho dentro da cabeca).
inline Pose Chain(const Pose& parent, const Pose& child) {
    Pose out;
    Mul(parent.q, child.q, out.q);
    Rotate(parent.q, child.p, out.p);
    for (int i = 0; i < 3; ++i) out.p[i] += parent.p[i];
    return out;
}

// Meias tangentes do frustum simetrico que contem os dois olhos (esquerda, direita, cima, baixo,
// com os sinais do XrFovf). Serve ao culling: a projecao de cada olho e a dele.
inline void Cover(const float left[4], const float right[4], float* tanH, float* tanV) {
    const float* eyes[2] = {left, right};
    *tanH = *tanV = 0;
    for (const float* e : eyes)
        for (int i = 0; i < 4; ++i) {
            float* side = i < 2 ? tanH : tanV;
            if (std::fabs(e[i]) > *side) *side = std::fabs(e[i]);
        }
}

// Projecao assimetrica de um olho sobre a do jogo (D3D, vetor-linha, mao direita: _34 = -1). As
// quatro tangentes seguem o XrFovf: esquerda e baixo sao negativas. Near e far ficam os do jogo.
inline void EyeProjection(float m[16], float tanLeft, float tanRight, float tanUp, float tanDown) {
    m[0] = 2 / (tanRight - tanLeft);
    m[5] = 2 / (tanUp - tanDown);
    m[8] = (tanRight + tanLeft) / (tanRight - tanLeft);
    m[9] = (tanUp + tanDown) / (tanUp - tanDown);
}

// Camada 2D do jogo (#40) como um plano parado a frente da cabeca: o centro do plano fica a "dist" metros
// na direcao do olhar; as bordas (NDC -1 e 1) ficam nas meias tangentes halfX e halfY vistas da cabeca.
// Para um olho com as tangentes t (esquerda, direita, cima, baixo, sinais do XrFovf) e deslocado "off"
// da cabeca (direita, cima, tras; metros), o NDC do jogo vai ao NDC do olho por ndc' = s * ndc + c.
// Exato para o plano perpendicular ao olhar (olhos paralelos a cabeca).
inline void HudPlane(const float t[4], const float off[3], float dist, float halfX, float halfY, float s[2],
                     float c[2]) {
    const float depth = dist + off[2];  // o olho atras da cabeca ve o plano mais longe
    const float w = t[1] - t[0], h = t[2] - t[3];
    s[0] = 2 * halfX * dist / (depth * w);
    s[1] = 2 * halfY * dist / (depth * h);
    c[0] = (-2 * off[0] / depth - (t[1] + t[0])) / w;
    c[1] = (-2 * off[1] / depth - (t[2] + t[3])) / h;
}

// Raio (origem o, direcao d, em LOCAL) contra o painel do OpenXR (#40). "panel" e a pose da camada: o
// centro do quad, ou o eixo do cilindro (OpenXR: o cilindro fica em volta do eixo Y da pose, com o
// centro da imagem em -Z). width = largura do quad, ou do arco; height = altura. uv: 0..1 da esquerda
// e de cima. false = nao acerta o painel (atras, paralelo, fora da imagem).
inline bool RayPanel(const float o[3], const float d[3], const Pose& panel, bool cylinder, float radius,
                     float width, float height, float uv[2]) {
    const float inv[4] = {-panel.q[0], -panel.q[1], -panel.q[2], panel.q[3]};
    const float rel[3] = {o[0] - panel.p[0], o[1] - panel.p[1], o[2] - panel.p[2]};
    float lo[3], ld[3];
    Rotate(inv, rel, lo);
    Rotate(inv, d, ld);
    float x, y;
    if (cylinder) {
        // x^2 + z^2 = r^2; de dentro, o acerto a frente e a raiz maior
        const float a = ld[0] * ld[0] + ld[2] * ld[2];
        if (a < 1e-8f) return false;
        const float b = 2 * (lo[0] * ld[0] + lo[2] * ld[2]);
        const float c = lo[0] * lo[0] + lo[2] * lo[2] - radius * radius;
        const float disc = b * b - 4 * a * c;
        if (disc < 0) return false;
        const float t = (-b + std::sqrt(disc)) / (2 * a);
        if (t <= 0) return false;
        const float hx = lo[0] + t * ld[0], hz = lo[2] + t * ld[2];
        x = std::atan2(hx, -hz) * radius;  // comprimento do arco a partir do centro
        y = lo[1] + t * ld[1];
    } else {
        if (ld[2] > -1e-6f) return false;  // o quad olha para +Z: o raio tem de ir para -Z
        const float t = -lo[2] / ld[2];
        if (t <= 0) return false;
        x = lo[0] + t * ld[0];
        y = lo[1] + t * ld[1];
    }
    uv[0] = 0.5f + x / width;
    uv[1] = 0.5f - y / height;
    return uv[0] >= 0 && uv[0] <= 1 && uv[1] >= 0 && uv[1] <= 1;
}

}  // namespace headmath
