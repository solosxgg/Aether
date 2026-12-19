// Passe 3a do DRAGOY Tracery: as ligações (Connection Lines) do frag do Tracery.aex, à parte do desenho.frag.
// A saída é o `maxLineAlpha` do plugin no pixel (o maior alfa entre as ligações), em bits (R32UI): o desenho.frag lê
// o mesmo float e compõe a camada das linhas na ordem do plugin. Um pixel do alvo = um pixel da camada, y em cima.
// Só as ligações da lista do bloco do pixel (ver desenho.frag e model/tracery/BlocosDoTracery).
uniform sampler2D uCaixas;     // RGBA32F 512×1: (xmin, ymin, xmax, ymax) em fração da camada, y em cima
uniform sampler2D uLigacoes;   // RGBA32F LARGURA_DAS_LIGACOES × n: (de, para)
uniform usampler2D uBlocos;
uniform usampler2D uIndices;
uniform int uBloco;

uniform float CONNECTION_LINE_THICKNESS;
uniform float CONNECTION_BEZIER_CURVATURE;
uniform int CONNECTION_ENABLE_DASH;
uniform float CONNECTION_LINE_DASH_LENGTH;
uniform float CONNECTION_LINE_GAP_LENGTH;
uniform int ARROW_ENABLED;
uniform float ARROW_SIZE;
uniform float ARROW_ANGLE;
uniform float ARROW_POSITION;
uniform int ARROW_FILLED;

out uvec4 fragColor;

#define LARGURA_DAS_LIGACOES 1024
#define LARGURA_DOS_INDICES 4096
#define MARKER_AA_SOFTNESS 0.5

vec2 resolution;

vec4 caixa(int i) { return texelFetch(uCaixas, ivec2(i, 0), 0); }

int indice(int k) { return int(texelFetch(uIndices, ivec2(k % LARGURA_DOS_INDICES, k / LARGURA_DOS_INDICES), 0).r); }

vec2 centro(int i) {
    vec4 b = caixa(i);
    return vec2((b.x + b.z) * 0.5 * resolution.x, (b.y + b.w) * 0.5 * resolution.y);
}

float getLineDistance(vec2 pos, vec2 lineStart, vec2 lineEnd, float thickness) {
    vec2 line = lineEnd - lineStart;
    vec2 perpendicular = normalize(vec2(-line.y, line.x));
    vec2 v = pos - lineStart;
    float parallelDist = dot(v, normalize(line));
    float perpDist = abs(dot(v, perpendicular));
    bool withinLine = parallelDist >= 0.0 && parallelDist <= length(line);
    if (!withinLine) {
        return min(length(pos - lineStart), length(pos - lineEnd));
    }
    return perpDist;
}

vec3 solveCubic(float a, float b, float c) {
    float p = b - a * a / 3.0, p3 = p * p * p;
    float q = a * (2.0 * a * a - 9.0 * b) / 27.0 + c;
    float d = q * q + 4.0 * p3 / 27.0;
    float offset = -a / 3.0;
    if (d >= 0.0) {
        float z = sqrt(d);
        vec2 x = (vec2(z, -z) - q) / 2.0;
        vec2 uv = sign(x) * pow(abs(x), vec2(1.0 / 3.0));
        return vec3(offset + uv.x + uv.y);
    }
    float v = acos(-sqrt(-27.0 / p3) * q / 2.0) / 3.0;
    float m = cos(v), n = sin(v) * 1.732050808;
    return vec3(m + m, -n - m, n - m) * sqrt(-p / 3.0) + offset;
}

float sdBezier(vec2 A, vec2 B, vec2 C, vec2 p) {
    B = mix(B + vec2(1e-4), B, abs(sign(B * 2.0 - A - C)));
    vec2 a = B - A, b = A - B * 2.0 + C, c = a * 2.0, d = A - p;
    vec3 k = vec3(3. * dot(a, b), 2. * dot(a, a) + dot(d, b), dot(d, a)) / dot(b, b);
    vec3 t = clamp(solveCubic(k.x, k.y, k.z), 0.0, 1.0);
    vec2 pos = A + (c + b * t.x) * t.x;
    float dis = length(pos - p);
    pos = A + (c + b * t.y) * t.y;
    dis = min(dis, length(pos - p));
    pos = A + (c + b * t.z) * t.z;
    dis = min(dis, length(pos - p));
    return dis;
}

vec2 generateBezierControlPoint(vec2 start, vec2 end, float curveFactor) {
    vec2 mid = mix(start, end, 0.5);
    if (curveFactor == 0.0) {
        vec2 dir = end - start;
        vec2 perp = normalize(vec2(-dir.y, dir.x)) * 0.5;
        return mid + perp;
    }
    vec2 dir = end - start;
    vec2 perp = normalize(vec2(-dir.y, dir.x)) * length(dir) * curveFactor;
    return mid + perp;
}

vec2 bezierTangent(vec2 A, vec2 B, vec2 C, float t) { return 2.0 * (1.0 - t) * (B - A) + 2.0 * t * (C - B); }

vec2 bezierPoint(vec2 A, vec2 B, vec2 C, float t) {
    float t1 = 1.0 - t;
    return t1 * t1 * A + 2.0 * t1 * t * B + t * t * C;
}

float drawArrowHead(vec2 pos, vec2 tip, vec2 tangent) {
    vec2 dir = normalize(tangent);
    vec2 perp = vec2(-dir.y, dir.x);
    vec2 arrowLeft = tip - dir * ARROW_SIZE - perp * ARROW_SIZE * ARROW_ANGLE;
    vec2 arrowRight = tip - dir * ARROW_SIZE + perp * ARROW_SIZE * ARROW_ANGLE;
    if (ARROW_FILLED != 0) {
        vec2 v0 = arrowRight - tip;
        vec2 v1 = arrowLeft - tip;
        vec2 v2 = pos - tip;
        float d00 = dot(v0, v0);
        float d01 = dot(v0, v1);
        float d11 = dot(v1, v1);
        float d20 = dot(v2, v0);
        float d21 = dot(v2, v1);
        float denom = d00 * d11 - d01 * d01;
        float v = (d11 * d20 - d01 * d21) / denom;
        float w = (d00 * d21 - d01 * d20) / denom;
        float u = 1.0 - v - w;
        if ((u >= 0.0) && (v >= 0.0) && (w >= 0.0)) return 1.0;
        float distTip = getLineDistance(pos, tip, arrowLeft, 1.0);
        distTip = min(distTip, getLineDistance(pos, tip, arrowRight, 1.0));
        distTip = min(distTip, getLineDistance(pos, arrowLeft, arrowRight, 1.0));
        return 1.0 - smoothstep(1.0 - MARKER_AA_SOFTNESS, 1.0 + MARKER_AA_SOFTNESS, distTip);
    }
    float distLeft = getLineDistance(pos, tip, arrowLeft, CONNECTION_LINE_THICKNESS);
    float distRight = getLineDistance(pos, tip, arrowRight, CONNECTION_LINE_THICKNESS);
    return 1.0 - smoothstep(CONNECTION_LINE_THICKNESS - MARKER_AA_SOFTNESS, CONNECTION_LINE_THICKNESS + MARKER_AA_SOFTNESS, min(distLeft, distRight));
}

// O trecho i (1…n) da tabela de comprimento do plugin: |B(i/n) − B((i − 1)/n)|.
float trechoDoArco(vec2 start, vec2 control, vec2 end, int i, int n) {
    float t1 = float(i - 1) / float(n);
    float t2 = float(i) / float(n);
    return length(bezierPoint(start, control, end, t2) - bezierPoint(start, control, end, t1));
}

float drawBezierLineAA(vec2 pos, vec2 start, vec2 end, vec2 control) {
    float dist = sdBezier(start, control, end, pos);
    float lineAlpha = 1.0 - smoothstep(CONNECTION_LINE_THICKNESS - MARKER_AA_SOFTNESS, CONNECTION_LINE_THICKNESS + MARKER_AA_SOFTNESS, dist);
    if (CONNECTION_ENABLE_DASH != 0 && lineAlpha > 0.0) {
        const int arcSamples = 50;
        float bestT = 0.0;
        float minDist = 1e10;
        const int findSamples = 50;
        for (int i = 0; i <= findSamples; i++) {
            float t = float(i) / float(findSamples);
            float d = length(pos - bezierPoint(start, control, end, t));
            if (d < minDist) { minDist = d; bestT = t; }
        }
        float tMin = max(0.0, bestT - 1.0 / float(findSamples));
        float tMax = min(1.0, bestT + 1.0 / float(findSamples));
        for (int i = 0; i < 6; i++) {
            float tMid = (tMin + tMax) * 0.5;
            vec2 pMid = bezierPoint(start, control, end, tMid);
            if (length(pos - pMid) < length(pos - bezierPoint(start, control, end, bestT))) bestT = tMid;
            float tQuarter = (tMin + tMid) * 0.5;
            float tThreeQuarter = (tMid + tMax) * 0.5;
            if (length(pos - bezierPoint(start, control, end, tQuarter)) < length(pos - bezierPoint(start, control, end, tThreeQuarter))) {
                tMax = tMid;
            } else {
                tMin = tMid;
            }
        }
        float arcLength = 0.0;
        int lowerIndex = 0;
        for (int i = 0; i < arcSamples; i++) {
            float t1 = float(i) / float(arcSamples);
            float t2 = float(i + 1) / float(arcSamples);
            if (bestT >= t1 && bestT <= t2) { lowerIndex = i; break; }
        }
        // A tabela arcLengths[0..50] do plugin (arcLengths[k] = soma dos trechos 1..k, na ordem), sem o vetor nem o
        // laço que guarda 4 valores no meio (os dois vão para a pilha nas Mali): a mesma soma, na mesma ordem, andando
        // até cada índice que a interpolação usa (lowerIndex − 1 … + 2) e depois até o fim.
        float acumulado = 0.0;
        int feito = 0;
        while (feito < lowerIndex - 1) { feito++; acumulado += trechoDoArco(start, control, end, feito, arcSamples); }
        float a0 = acumulado;
        while (feito < lowerIndex) { feito++; acumulado += trechoDoArco(start, control, end, feito, arcSamples); }
        float a1 = acumulado;
        while (feito < lowerIndex + 1) { feito++; acumulado += trechoDoArco(start, control, end, feito, arcSamples); }
        float a2 = acumulado;
        float a3 = 0.0;   // além do índice 50 o plugin não escreve (e nem usa)
        if (lowerIndex + 2 <= arcSamples) {
            while (feito < lowerIndex + 2) { feito++; acumulado += trechoDoArco(start, control, end, feito, arcSamples); }
            a3 = acumulado;
        }
        while (feito < arcSamples) { feito++; acumulado += trechoDoArco(start, control, end, feito, arcSamples); }
        float totalLength = acumulado;
        float t = (bestT - float(lowerIndex) / float(arcSamples)) * float(arcSamples);
        if (lowerIndex > 0 && lowerIndex < arcSamples - 1) {
            float t0 = a0;
            float t1 = a1;
            float t2 = a2;
            float t3 = a3;
            float c1 = t1;
            float c2 = 0.5 * (t2 - t0);
            float c3 = t0 - 2.5 * t1 + 2.0 * t2 - 0.5 * t3;
            float c4 = -0.5 * t0 + 1.5 * t1 - 1.5 * t2 + 0.5 * t3;
            arcLength = ((c4 * t + c3) * t + c2) * t + c1;
        } else {
            arcLength = mix(a1, a2, t);
        }
        float dashLength = CONNECTION_LINE_DASH_LENGTH;
        float gapLength = CONNECTION_LINE_GAP_LENGTH;
        float patternLength = dashLength + gapLength;
        float distanceFromEnd = totalLength - arcLength;
        float roundedDistanceFromEnd = round(distanceFromEnd);
        int segmentNumber = int(floor(roundedDistanceFromEnd / patternLength));
        float segmentPos = roundedDistanceFromEnd - float(segmentNumber) * patternLength;
        bool inDash = segmentPos < dashLength;
        if (roundedDistanceFromEnd < dashLength) inDash = true;
        if (!inDash) lineAlpha = 0.0;
    }
    return lineAlpha;
}

float drawConnectingLineAA(vec2 pos, vec2 start, vec2 end) {
    vec2 control = generateBezierControlPoint(start, end, CONNECTION_BEZIER_CURVATURE);
    // fora do retângulo dos pontos de controle + a espessura (e a seta), a linha dá 0 (ver o topo)
    float folga = CONNECTION_LINE_THICKNESS + MARKER_AA_SOFTNESS + 1.0;
    if (ARROW_ENABLED != 0) {
        folga = max(folga, ARROW_SIZE * sqrt(1.0 + ARROW_ANGLE * ARROW_ANGLE) + max(CONNECTION_LINE_THICKNESS, 1.0) + MARKER_AA_SOFTNESS + 1.0);
    }
    vec2 lo = min(min(start, end), control) - vec2(folga);
    vec2 hi = max(max(start, end), control) + vec2(folga);
    if (pos.x < lo.x || pos.y < lo.y || pos.x > hi.x || pos.y > hi.y) return 0.0;
    float lineAlpha = drawBezierLineAA(pos, start, end, control);
    float arrowAlpha = 0.0;
    if (ARROW_ENABLED != 0) {
        vec2 arrowPoint = bezierPoint(start, control, end, ARROW_POSITION);
        vec2 arrowTangent = bezierTangent(start, control, end, ARROW_POSITION);
        arrowAlpha = drawArrowHead(pos, arrowPoint, arrowTangent);
    }
    return max(lineAlpha, arrowAlpha);
}

void main() {
    ivec2 local = ivec2(gl_FragCoord.xy);
    resolution = vec2(uTamanho);
    vec2 uv = (vec2(local) + 0.5) / resolution;
    vec2 currentPos = uv * resolution;
    ivec2 lista = ivec2(texelFetch(uBlocos, local / uBloco, 0).zw);
    float maxLineAlpha = 0.0;
    for (int k = 0; k < lista.y; k++) {
        int e = indice(lista.x + k);
        vec4 par = texelFetch(uLigacoes, ivec2(e % LARGURA_DAS_LIGACOES, e / LARGURA_DAS_LIGACOES), 0);
        float a = drawConnectingLineAA(currentPos, centro(int(par.x)), centro(int(par.y)));
        maxLineAlpha = max(maxLineAlpha, a);
    }
    fragColor = uvec4(floatBitsToUint(maxLineAlpha), 0u, 0u, 0u);
}
