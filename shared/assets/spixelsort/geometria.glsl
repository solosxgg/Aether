// ---- de que linha é cada pixel, e onde ------------------------------------------------------------------------
uniform int uEfeito;           // 0 retas, 1 raios, 2 círculos
// Retas: a reta sai de cada pixel da beira e anda um passo no eixo maior (U); no menor (V), piso(passos · inclinação).
uniform bool uDeitada;         // o eixo maior é x
uniform bool uEspelha;         // x contado da direita (inclinação negativa)
uniform float uInclina;        // passo no eixo menor, 0..1
uniform bool uAvanca;          // o efeito anda no sentido de U
// Raios e círculos
uniform vec2 uCentro;          // px da camada
uniform vec4 uPolar;           // raio de dentro, comprimento (ou espessura), a variação do começo, ângulo do começo (rad)
uniform vec2 uArco;            // quantos rad se ordenam; e a variação, em rad (círculos)
uniform int uSemente;

const float FOLGA = 5e-4;      // medido: 414 · tan 10° = 72,9996 conta como 73
const float VOLTA = 6.283185307179586;

int grau(int p) {
    float v = float(p) * uInclina;
    return uEspelha && !uDeitada ? int(ceil(v - FOLGA)) : int(floor(v + FOLGA));
}

ivec2 eixos() { return uDeitada ? uTamanho : uTamanho.yx; }     // (passos no eixo maior, no menor)

/** (U, V) -> pixel. */
ivec2 noPixel(int U, int V) {
    ivec2 p = uDeitada ? ivec2(U, V) : ivec2(V, U);
    if (uEspelha) p.x = uTamanho.x - 1 - p.x;
    return p;
}

float sorteDaLinha(int linha, uint qual) { return sorteio(uint(linha + 70000), uint(uSemente), qual); }

float raioBase() { return uEfeito == 1 ? uPolar.x * (1.0 - uPolar.z) : uPolar.x; }

/** Quantos pixels tem o círculo `linha`. */
int doCirculo(int linha) { return clamp(int(ceil((uPolar.x + float(linha) + 0.5) * uArco.x)), 1, uGrade.x); }

/**
 * O elemento `t` da grade: o pixel dele (falso = não há) e o nome da linha (as retas do triângulo, negativas).
 * `ultimo`: as pontas que não entram na ordem (medido): na reta deitada ou de pé, o último pixel no sentido em que o
 * efeito anda; na inclinada, os dois da ponta de U.
 */
bool elemento(ivec2 t, out ivec2 p, out int linha, out bool ultimo) {
    p = ivec2(0);
    linha = t.y;
    ultimo = false;
    if (uEfeito == 0) {
        ivec2 n = eixos();
        int U = t.x, V;
        if (t.y < n.y) {
            V = t.y + grau(U);
            ultimo = uInclina <= 1e-6 ? U == (uAvanca ? n.x - 1 : 0) : U >= n.x - 2 || t.y + grau(U + 2) >= n.y;
        } else {
            // as retas que saem da beira do outro lado, duas por linha da grade: u0 e nu − u0
            int u0 = t.y - n.y + 1, pos = t.x;
            if (pos >= n.x - u0) { pos -= n.x - u0; u0 = n.x - u0; if (2 * u0 == n.x) return false; }
            linha = -u0;
            U = u0 + pos;
            V = grau(pos);
            ultimo = U >= n.x - 2 || grau(pos + 2) >= n.y;
        }
        if (U >= n.x || V >= n.y) return false;
        p = noPixel(U, V);
        return true;
    }
    float r, a;
    if (uEfeito == 1) {
        r = raioBase() + float(t.x) + 0.5;
        a = uPolar.w + (float(t.y) + 0.5) / float(uGrade.y) * uArco.x;
        float ini = uPolar.x * (1.0 + uPolar.z * (2.0 * sorteDaLinha(t.y, 3u) - 1.0));
        if (r < ini || r >= ini + uPolar.y) return false;
        ultimo = r + 1.0 >= ini + uPolar.y;
    } else {
        int n = doCirculo(t.y);
        if (t.x >= n) return false;
        r = uPolar.x + float(t.y) + 0.5;
        a = uPolar.w + (2.0 * sorteDaLinha(t.y, 3u) - 1.0) * uArco.y + (float(t.x) + 0.5) / float(n) * uArco.x;
        ultimo = t.x == n - 1 && uArco.x < VOLTA - 1e-3;
    }
    p = ivec2(floor(uCentro + vec2(cos(a), -sin(a)) * r));
    return all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, uTamanho));
}

/** O elemento da grade que cobre o pixel `p`; x = −1: nenhum. */
ivec2 elementoPerto(ivec2 p) {
    const ivec2 NENHUM = ivec2(-1);
    if (uEfeito == 0) {
        ivec2 n = eixos();
        if (uEspelha) p.x = uTamanho.x - 1 - p.x;
        int U = uDeitada ? p.x : p.y, V = uDeitada ? p.y : p.x;
        int v0 = V - grau(U);
        if (uInclina <= 1e-6) return ivec2(U, v0);
        // no triângulo as retas se sobrepõem: vale a última que o efeito escreve
        bool maior = uDeitada != uEspelha;
        if (v0 > 0 || (v0 == 0 && !maior)) return ivec2(U, v0);
        int lo, hi;
        if (uEspelha && !uDeitada) {
            hi = U - int(floor((float(V - 1) + FOLGA) / uInclina)) - 1;
            lo = U - int(floor((float(V) + FOLGA) / uInclina));
        } else {
            hi = U - int(ceil((float(V) - FOLGA) / uInclina));
            lo = U - int(ceil((float(V + 1) - FOLGA) / uInclina)) + 1;
        }
        hi = min(hi, U);
        lo = max(lo, 1);
        if (v0 == 0 && hi < 1) return ivec2(U, 0);
        int u0 = maior ? hi : lo;
        int pos = U - u0;
        if (u0 < 1 || pos < 0) return NENHUM;
        return 2 * u0 <= n.x ? ivec2(pos, n.y + u0 - 1) : ivec2(u0 + pos, n.y + n.x - u0 - 1);
    }
    vec2 d = vec2(p) + 0.5 - uCentro;
    float r = length(d);
    float a = atan(-d.y, d.x) - uPolar.w;
    if (uEfeito == 1) {
        a -= floor(a / VOLTA) * VOLTA;
        int linha = int(floor(a / uArco.x * float(uGrade.y))), pos = int(floor(r - raioBase()));
        return a >= uArco.x || linha >= uGrade.y || pos < 0 || pos >= uGrade.x ? NENHUM : ivec2(pos, linha);
    }
    int linha = int(floor(r - uPolar.x));
    if (r < uPolar.x || linha >= uGrade.y) return NENHUM;
    a -= (2.0 * sorteDaLinha(linha, 3u) - 1.0) * uArco.y;
    a -= floor(a / VOLTA) * VOLTA;
    int n = doCirculo(linha);
    return a >= uArco.x ? NENHUM : ivec2(min(int(floor(a / uArco.x * float(n))), n - 1), linha);
}

/** O mesmo, só se o elemento cai mesmo em `p`: um círculo não passa por todo pixel, e os furos ficam como estavam (medido). */
ivec2 elementoDe(ivec2 p) {
    ivec2 t = elementoPerto(p);
    if (uEfeito != 2 || t.x < 0) return t;
    ivec2 achado = ivec2(-1), q;
    int nome;
    bool ultimo;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        ivec2 e = t + ivec2(x, y);
        if (all(greaterThanEqual(e, ivec2(0))) && all(lessThan(e, uGrade)) && elemento(e, q, nome, ultimo) && q == p) achado = e;
    }
    return achado;
}
