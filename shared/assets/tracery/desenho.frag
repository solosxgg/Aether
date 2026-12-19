// Passe 2 do DRAGOY Tracery: o frag do Tracery.aex (texto em 0x5f9610, `tools/dragoytracery/plugin/frag.glsl`) em
// GLSL ES, conta por conta. O que muda e por quê:
//  - o UBO `bboxes[512]` vira a textura RGBA32F 512×1 `uCaixas` (o GLES não garante 8 KB de uniform no fragment);
//  - as ligações (Connection Type) vêm prontas da CPU em `uLigacoes` (pares de índices): no plugin o MST (Prim, até 64
//    vértices) é refeito em CADA pixel; a lista é a mesma (`model/tracery/DeteccaoDoTracery.ligacoes`);
//  - uma ligação só é medida se o pixel está no retângulo dos 3 pontos da Bézier mais a espessura (e a seta): fora
//    dele a curva dá alfa 0 de qualquer jeito (a Bézier fica no triângulo dos pontos de controle);
//  - as ligações (Bézier, traço, seta) são o passe à parte `linhas.frag`, que entrega o maior alfa delas por pixel
//    (o `maxLineAlpha` do plugin, em bits: o mesmo float). Juntas aqui o shader ia para a pilha nas Mali;
//  - os laços "para cada caixa" e "para cada ligação" andam só pela lista do BLOCO do pixel (`uBlocos`/`uIndices`,
//    montada na CPU em `model/tracery/BlocosDoTracery`): um bloco lista toda caixa e ligação que pode dar algo nele
//    (o retângulo de cada uma, com folga), na ordem de sempre. As que ficam de fora dariam 0 / falso no pixel; o texto,
//    que mistura em ordem, anda na mesma ordem. O resultado é o mesmo do laço inteiro;
//  - a máscara vem pronta do passe 1 (`uMascara`, a mesma conta; só existe no Show Mask);
//  - o `fwidth` da fonte é a derivada exata (a coordenada do glifo é linear no pixel): no GLES a derivada dentro de
//    `if` por caixa não é garantida;
//  - a camada é o retângulo uTamanho do buffer; o y do plugin é o de CIMA (ver comum.glsl). Fora da camada: copia.
//  - [uEscala]: a prévia reduzida. As medidas em px já vêm × escala do Kotlin; o texto escala aqui e os números
//    mostram a posição em px da camada cheia.
// O watermark (só na versão trial) não entra.
uniform sampler2D uEntrada;    // o buffer da cadeia (cor pré-multiplicada)
uniform sampler2D uMascara;    // RGBA8 do tamanho da camada, y em cima
uniform sampler2D uCaixas;     // RGBA32F 512×1: (xmin, ymin, xmax, ymax) em fração da camada, y em cima
uniform usampler2D uLinhas;    // R32UI do tamanho da camada (y em cima): o alfa das ligações (linhas.frag)
uniform int uTemLinhas;        // 0 = sem o passe das linhas (Connection Lines desligado ou < 2 caixas)
uniform sampler2D fontTexture; // o atlas MSDF 512×512 do plugin (LINEAR, CLAMP, sem inverter)
uniform usampler2D uBlocos;    // RGBA32UI, um por bloco: (início e nº das caixas, início e nº das ligações) em uIndices
uniform usampler2D uIndices;   // R32UI LARGURA_DOS_INDICES × n: os índices das listas
uniform int uBloco;            // o lado do bloco, em px da camada
uniform float uEscala;

uniform int showMask;
uniform int bboxCount;
uniform int alphaLayerMode;

uniform vec4 BOX_BORDER_COLOR;
uniform float BOX_BORDER_THICKNESS;
uniform vec4 BOX_FILL_COLOR;
uniform float BOX_FILL_OPACITY;
uniform int BOX_ENABLED;
uniform int BOX_ENABLE_GAP;
uniform float BOX_GAP_SIZE;

uniform vec4 TEXT_COLOR;
uniform float TEXT_SCALE;
uniform float TEXT_VERTICAL_OFFSET;
uniform int TEXT_ENABLED;

uniform int MARKER_TYPE;
uniform int MARKER_ENABLED;
uniform vec4 MARKER_COLOR;
uniform float MARKER_SIZE;
uniform float MARKER_LINE_THICKNESS;

uniform vec4 CONNECTION_LINE_COLOR;

out vec4 fragColor;

#define LARGURA_DOS_INDICES 4096
#define MAX_DIGITS 4
const int MARKER_TYPE_DOT = 0;
const int MARKER_TYPE_PLUS = 1;
const int MARKER_TYPE_CROSS = 2;
#define MARKER_AA_SOFTNESS 0.5
#define ATLAS_WIDTH 512.0
#define ATLAS_HEIGHT 512.0
#define DISTANCE_RANGE 6.0
#define EMRANGE 1.0
#define UV_OFFSET 0.01
#define GLYPH_THICKNESS 0.45
#define GLYPH_HEIGHT_BASE 136.0
#define GLYPH_WIDTH_BASE 83.0
#define CHAR_SPACING 0.85
#define GLYPH_SHRINK 0.75
#define UV_SAFETY_MARGIN 0.05
#define RENDER_TEXT_SCALE 0.03
#define GLYPH_COLON 10
#define GLYPH_X 11
#define GLYPH_Y 12
#define BBOX_TEXT_OFFSET_Y 0.01

vec2 resolution;

vec4 caixa(int i) { return texelFetch(uCaixas, ivec2(i, 0), 0); }

int indice(int k) { return int(texelFetch(uIndices, ivec2(k % LARGURA_DOS_INDICES, k / LARGURA_DOS_INDICES), 0).r); }
// a k-ésima caixa da lista do bloco [lista] = (início, nº) (por parâmetro: global mudada no main vai para a pilha
// nas Mali)
int caixaDoBloco(ivec2 lista, int k) { return indice(lista.x + k); }

bool isInsideBorder(vec2 uv, vec4 bbox, float pixelWidth) {
    vec2 pixelCoord = uv * resolution;
    vec2 bboxMinPixel = bbox.xy * resolution;
    vec2 bboxMaxPixel = bbox.zw * resolution;
    float edgeWidth = max(1.0, pixelWidth);
    bool nearHorizontalEdge = (abs(pixelCoord.y - bboxMinPixel.y) < edgeWidth) || (abs(pixelCoord.y - bboxMaxPixel.y) < edgeWidth);
    bool nearVerticalEdge = (abs(pixelCoord.x - bboxMinPixel.x) < edgeWidth) || (abs(pixelCoord.x - bboxMaxPixel.x) < edgeWidth);
    bool insideBox = uv.x >= bbox.x && uv.x <= bbox.z && uv.y >= bbox.y && uv.y <= bbox.w;
    if (BOX_ENABLE_GAP != 0 && insideBox && (nearHorizontalEdge || nearVerticalEdge)) {
        float horizontalLength = (bbox.z - bbox.x) * resolution.x;
        float verticalLength = (bbox.w - bbox.y) * resolution.y;
        float centerX = (bboxMinPixel.x + bboxMaxPixel.x) * 0.5;
        float centerY = (bboxMinPixel.y + bboxMaxPixel.y) * 0.5;
        float horizontalGapSize = horizontalLength * BOX_GAP_SIZE * 0.5;
        float verticalGapSize = verticalLength * BOX_GAP_SIZE * 0.5;
        if (nearHorizontalEdge) {
            if (abs(pixelCoord.x - centerX) < horizontalGapSize) return false;
        }
        if (nearVerticalEdge) {
            if (abs(pixelCoord.y - centerY) < verticalGapSize) return false;
        }
    }
    return insideBox && (nearHorizontalEdge || nearVerticalEdge);
}

bool isInsideAnyBorder(vec2 uv, float pixelWidth, ivec2 lista) {
    if (bboxCount <= 0 || BOX_ENABLED == 0) return false;
    for (int k = 0; k < lista.y; k++) {
        if (isInsideBorder(uv, caixa(caixaDoBloco(lista, k)), pixelWidth)) return true;
    }
    return false;
}

bool isInsideBoxFill(vec2 uv, vec4 bbox) {
    if (bbox.z <= bbox.x || bbox.w <= bbox.y) return false;
    return uv.x >= bbox.x && uv.x <= bbox.z && uv.y >= bbox.y && uv.y <= bbox.w;
}

bool isInsideAnyBoxFill(vec2 uv, ivec2 lista) {
    if (bboxCount <= 0 || BOX_ENABLED == 0) return false;
    for (int k = 0; k < lista.y; k++) {
        if (isInsideBoxFill(uv, caixa(caixaDoBloco(lista, k)))) return true;
    }
    return false;
}

int mod10(int value) { return value - (value / 10) * 10; }

int getDigitFromLeft(int position, int value, int totalDigits) {
    int power = 1;
    for (int i = 0; i < 3; i++) {
        if (i < totalDigits - position - 1) power *= 10;
    }
    return mod10(value / power);
}

int countDigits(int value) {
    if (value < 10) return 1;
    if (value < 100) return 2;
    if (value < 1000) return 3;
    return 4;
}

float median(float r, float g, float b) { return max(min(r, g), min(max(r, g), b)); }

// O retângulo do glifo no atlas (em px, y = 0 na linha 0 do arquivo: o plugin não inverte).
void glyphRect(int glyphIndex, out vec2 start, out vec2 end) {
    if (glyphIndex == 0) { start = vec2(0.0, 511.0 - 511.0); end = vec2(82.0, 511.0 - 376.5); }
    else if (glyphIndex == 1) { start = vec2(83.0, 511.0 - 511.0); end = vec2(165.0, 511.0 - 376.0); }
    else if (glyphIndex == 2) { start = vec2(166.0, 511.0 - 511.0); end = vec2(248.0, 511.0 - 376.0); }
    else if (glyphIndex == 3) { start = vec2(249.0, 511.0 - 511.0); end = vec2(331.0, 511.0 - 376.0); }
    else if (glyphIndex == 4) { start = vec2(332.0, 511.0 - 511.0); end = vec2(414.0, 511.0 - 376.0); }
    else if (glyphIndex == 5) { start = vec2(415.0, 511.0 - 511.0); end = vec2(497.0, 511.0 - 376.0); }
    else if (glyphIndex == 6) { start = vec2(0.0, 511.0 - 375.0); end = vec2(82.0, 511.0 - 240.0); }
    else if (glyphIndex == 7) { start = vec2(83.0, 511.0 - 375.0); end = vec2(165.0, 511.0 - 240.0); }
    else if (glyphIndex == 8) { start = vec2(166.0, 511.0 - 375.0); end = vec2(248.0, 511.0 - 240.0); }
    else if (glyphIndex == 9) { start = vec2(249.0, 511.0 - 375.0); end = vec2(331.0, 511.0 - 240.0); }
    else if (glyphIndex == GLYPH_COLON) { start = vec2(332.0, 511.0 - 375.0); end = vec2(414.0, 511.0 - 240.0); }
    else if (glyphIndex == GLYPH_X) { start = vec2(415.0, 511.0 - 375.0); end = vec2(497.0, 511.0 - 240.0); }
    else if (glyphIndex == GLYPH_Y) { start = vec2(0.0, 511.0 - 239.0); end = vec2(82.0, 511.0 - 104.0); }
    else { start = vec2(0.0, 511.0 - 511.0); end = vec2(82.0, 511.0 - 376.0); }
    start /= vec2(ATLAS_WIDTH, ATLAS_HEIGHT);
    end /= vec2(ATLAS_WIDTH, ATLAS_HEIGHT);
}

float glyphWidthPx() { return GLYPH_WIDTH_BASE * TEXT_SCALE * RENDER_TEXT_SCALE * GLYPH_SHRINK * uEscala; }
float glyphHeightPx() { return GLYPH_HEIGHT_BASE * TEXT_SCALE * RENDER_TEXT_SCALE * GLYPH_SHRINK * uEscala; }
float spacingPx() { return GLYPH_WIDTH_BASE * TEXT_SCALE * RENDER_TEXT_SCALE * CHAR_SPACING * uEscala; }

// fillGlyph(getGlyphTexCoord(...)) do plugin. O `fwidth(texCoord)` é a derivada exata: a coordenada anda
// (end − start)·(1 − 2·UV_SAFETY_MARGIN)/tamanho do glifo por pixel, x só com x e y só com y.
vec4 drawGlyph(int glyphIndex, vec2 localUV, vec3 fgColor) {
    vec2 start, end;
    glyphRect(glyphIndex, start, end);
    vec2 texCoord = mix(start, end, localUV);
    vec3 msd = textureLod(fontTexture, clamp(texCoord, vec2(UV_OFFSET), vec2(1.0 - UV_OFFSET)), 0.0).rgb;
    float sd = median(msd.r, msd.g, msd.b);
    float adjustedSd = (EMRANGE < 0.0) ? (1.0 - sd) : sd;
    vec2 fw = abs(end - start) * (1.0 - 2.0 * UV_SAFETY_MARGIN) / vec2(glyphWidthPx(), glyphHeightPx());
    vec2 unitRange = vec2(1.0) / vec2(ATLAS_WIDTH, ATLAS_HEIGHT);
    vec2 screenTexSize = vec2(1.0) / fw;
    float basePxRange = DISTANCE_RANGE * dot(unitRange, screenTexSize);
    float pxRange = basePxRange * 1.2 + 0.75;
    float screenPxDistance = pxRange * (adjustedSd - GLYPH_THICKNESS);
    float opacity = clamp(screenPxDistance + 0.5, 0.0, 1.0);
    opacity = smoothstep(0.01, 0.75, opacity);
    return vec4(fgColor * opacity, opacity);
}

bool checkGlyphIntersection(vec2 fragPos, vec2 glyphPos, out vec2 localUV) {
    float finalGlyphWidth = glyphWidthPx();
    float finalGlyphHeight = glyphHeightPx();
    vec2 glyphCenter = glyphPos + vec2(finalGlyphWidth * 0.5);
    vec2 glyphPosAdjusted = glyphCenter - vec2(finalGlyphWidth, finalGlyphHeight) * 0.5;
    bool isInside = fragPos.x >= glyphPosAdjusted.x && fragPos.x < glyphPosAdjusted.x + finalGlyphWidth &&
        fragPos.y >= glyphPosAdjusted.y && fragPos.y < glyphPosAdjusted.y + finalGlyphHeight;
    localUV = vec2(0.0);
    if (isInside) {
        vec2 normalizedPos = (fragPos - glyphPosAdjusted) / vec2(finalGlyphWidth, finalGlyphHeight);
        localUV = mix(vec2(UV_SAFETY_MARGIN), vec2(1.0 - UV_SAFETY_MARGIN), normalizedPos);
    }
    return isInside;
}

bool isInsideBBoxTextArea(vec2 uv, vec4 bbox, out vec2 fragPos, out int bboxXCoord, out int bboxYCoord) {
    float finalGlyphHeight = glyphHeightPx();
    float finalSpacing = spacingPx();
    // os números: a posição em px da camada CHEIA (na prévia reduzida, a mesma do export)
    bboxXCoord = int(bbox.x * resolution.x / uEscala);
    bboxYCoord = int(bbox.y * resolution.y / uEscala);
    int xDigits = countDigits(bboxXCoord);
    int yDigits = countDigits(bboxYCoord);
    float totalTextWidth = (float(xDigits) + float(yDigits) + 5.0) * finalSpacing;
    float startX = bbox.x * resolution.x;
    float scaledVerticalOffset = BBOX_TEXT_OFFSET_Y * max(1.0, TEXT_SCALE / 2.0);
    float verticalPadding = 2.0 * max(1.0, TEXT_SCALE / 2.0) * uEscala;
    float userOffset = TEXT_VERTICAL_OFFSET * resolution.y;
    float startY = bbox.y * resolution.y - resolution.y * scaledVerticalOffset - finalGlyphHeight - verticalPadding - userOffset;
    float textAreaHeight = finalGlyphHeight + verticalPadding * 2.0;
    bool insideYArea = uv.y * resolution.y >= startY && uv.y * resolution.y < startY + textAreaHeight;
    bool insideXArea = uv.x * resolution.x >= startX - finalSpacing * 0.5 && uv.x * resolution.x < startX + totalTextWidth + finalSpacing * 0.5;
    fragPos = vec2(uv.x * resolution.x - startX, uv.y * resolution.y - (startY + verticalPadding));
    return insideXArea && insideYArea;
}

vec4 renderBBoxCoordinates(vec2 uvCoords, ivec2 lista) {
    if (TEXT_ENABLED == 0 || bboxCount <= 0) return vec4(0.0);
    float finalSpacing = spacingPx();
    vec4 accumulatedColor = vec4(0.0);
    for (int k = 0; k < lista.y; k++) {
        vec2 fragPos;
        int bboxXCoord, bboxYCoord;
        if (isInsideBBoxTextArea(uvCoords, caixa(caixaDoBloco(lista, k)), fragPos, bboxXCoord, bboxYCoord)) {
            int xDigits = countDigits(bboxXCoord);
            int yDigits = countDigits(bboxYCoord);
            vec2 localUV;
            vec2 startPos = vec2(0.0);
            if (checkGlyphIntersection(fragPos, startPos, localUV)) {
                vec4 g = drawGlyph(GLYPH_X, localUV, TEXT_COLOR.rgb);
                accumulatedColor = mix(accumulatedColor, g, g.a);
            }
            if (checkGlyphIntersection(fragPos, startPos + vec2(finalSpacing, 0.0), localUV)) {
                vec4 g = drawGlyph(GLYPH_COLON, localUV, TEXT_COLOR.rgb);
                accumulatedColor = mix(accumulatedColor, g, g.a);
            }
            for (int j = 0; j < MAX_DIGITS; j++) {
                if (j >= xDigits) break;
                vec2 digitPos = startPos + vec2((float(j) + 2.0) * finalSpacing, 0.0);
                if (checkGlyphIntersection(fragPos, digitPos, localUV)) {
                    vec4 g = drawGlyph(getDigitFromLeft(j, bboxXCoord, xDigits), localUV, TEXT_COLOR.rgb);
                    accumulatedColor = mix(accumulatedColor, g, g.a);
                }
            }
            if (checkGlyphIntersection(fragPos, startPos + vec2((float(xDigits) + 3.0) * finalSpacing, 0.0), localUV)) {
                vec4 g = drawGlyph(GLYPH_Y, localUV, TEXT_COLOR.rgb);
                accumulatedColor = mix(accumulatedColor, g, g.a);
            }
            if (checkGlyphIntersection(fragPos, startPos + vec2((float(xDigits) + 4.0) * finalSpacing, 0.0), localUV)) {
                vec4 g = drawGlyph(GLYPH_COLON, localUV, TEXT_COLOR.rgb);
                accumulatedColor = mix(accumulatedColor, g, g.a);
            }
            for (int j = 0; j < MAX_DIGITS; j++) {
                if (j >= yDigits) break;
                vec2 digitPos = startPos + vec2((float(xDigits) + float(j) + 5.0) * finalSpacing, 0.0);
                if (checkGlyphIntersection(fragPos, digitPos, localUV)) {
                    vec4 g = drawGlyph(getDigitFromLeft(j, bboxYCoord, yDigits), localUV, TEXT_COLOR.rgb);
                    accumulatedColor = mix(accumulatedColor, g, g.a);
                }
            }
        }
    }
    return accumulatedColor;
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

float drawDotAA(vec2 pos, vec2 center) {
    float dist = distance(pos, center);
    return 1.0 - smoothstep(MARKER_SIZE - MARKER_AA_SOFTNESS, MARKER_SIZE + MARKER_AA_SOFTNESS, dist);
}

float drawPlusAA(vec2 pos, vec2 center) {
    float h = getLineDistance(pos, center + vec2(-MARKER_SIZE / 2.0, 0.0), center + vec2(MARKER_SIZE / 2.0, 0.0), MARKER_LINE_THICKNESS);
    float v = getLineDistance(pos, center + vec2(0.0, -MARKER_SIZE / 2.0), center + vec2(0.0, MARKER_SIZE / 2.0), MARKER_LINE_THICKNESS);
    return 1.0 - smoothstep(MARKER_LINE_THICKNESS - MARKER_AA_SOFTNESS, MARKER_LINE_THICKNESS + MARKER_AA_SOFTNESS, min(h, v));
}

float drawCrossAA(vec2 pos, vec2 center) {
    float d1 = getLineDistance(pos, center + vec2(-MARKER_SIZE / 2.0, -MARKER_SIZE / 2.0), center + vec2(MARKER_SIZE / 2.0, MARKER_SIZE / 2.0), MARKER_LINE_THICKNESS);
    float d2 = getLineDistance(pos, center + vec2(-MARKER_SIZE / 2.0, MARKER_SIZE / 2.0), center + vec2(MARKER_SIZE / 2.0, -MARKER_SIZE / 2.0), MARKER_LINE_THICKNESS);
    return 1.0 - smoothstep(MARKER_LINE_THICKNESS - MARKER_AA_SOFTNESS, MARKER_LINE_THICKNESS + MARKER_AA_SOFTNESS, min(d1, d2));
}

float drawCenterMarkerAA(vec2 pos, vec2 center, int markerType) {
    switch (markerType) {
        case MARKER_TYPE_DOT: return drawDotAA(pos, center);
        case MARKER_TYPE_PLUS: return drawPlusAA(pos, center);
        case MARKER_TYPE_CROSS: return drawCrossAA(pos, center);
        default: return 0.0;
    }
}

// A mistura de uma camada do plugin (layerAlpha > 0) sobre o que já foi composto, cor pré-multiplicada.
void compor(inout vec4 g, vec4 camada) {
    if (camada.a > 0.0) {
        g.rgb = g.rgb * (1.0 - camada.a) + camada.rgb;
        g.a = g.a + camada.a * (1.0 - g.a);
    }
}

vec2 centro(int i) {
    vec4 b = caixa(i);
    return vec2((b.x + b.z) * 0.5 * resolution.x, (b.y + b.w) * 0.5 * resolution.y);
}

void main() {
    ivec2 frag = ivec2(gl_FragCoord.xy);
    ivec2 local = daCamada(frag);
    if (local.x < 0 || local.y < 0 || local.x >= uTamanho.x || local.y >= uTamanho.y) {
        fragColor = texelFetch(uEntrada, frag, 0);
        return;
    }
    resolution = vec2(uTamanho);
    vec2 uv = (vec2(local) + 0.5) / resolution;

    vec4 origSample = texelFetch(uEntrada, frag, 0);   // já pré-multiplicada (o convertARGBtoPremultipliedRGBA)

    // o bloco do pixel; a lista é lida de novo onde é usada (guardada viva o shader todo, vai para a pilha nas Mali)
    ivec2 bloco = local / uBloco;

    vec4 colourOut;
    if (alphaLayerMode != 0) {
        colourOut = vec4(0.0);
    } else if (showMask != 0) {
        float binaryMask = texelFetch(uMascara, local, 0).r;
        colourOut = vec4(vec3(binaryMask), 1.0);
    } else {
        colourOut = origSample;
    }

    vec2 currentPos = uv * resolution;
    // As 5 camadas do plugin (preenchimento, bordas, linhas, marcadores, texto), compostas na mesma ordem logo que
    // ficam prontas (sem o vetor local: pilha nas Mali).
    vec4 compositedGraphics = vec4(0.0);

    if (BOX_FILL_OPACITY > 0.0 && isInsideAnyBoxFill(uv, ivec2(texelFetch(uBlocos, bloco, 0).xy))) {
        float fillAlpha = BOX_FILL_COLOR.a * BOX_FILL_OPACITY;
        compor(compositedGraphics, vec4(BOX_FILL_COLOR.rgb * fillAlpha, fillAlpha));
    }
    if (isInsideAnyBorder(uv, BOX_BORDER_THICKNESS, ivec2(texelFetch(uBlocos, bloco, 0).xy))) {
        float borderAlpha = BOX_BORDER_COLOR.a;
        compor(compositedGraphics, vec4(BOX_BORDER_COLOR.rgb * borderAlpha, borderAlpha));
    }
    if (uTemLinhas != 0) {
        // o maior alfa das ligações no pixel, do passe linhas.frag (o float em bits)
        float maxLineAlpha = uintBitsToFloat(texelFetch(uLinhas, local, 0).r);
        if (maxLineAlpha > 0.0) {
            float finalAlpha = maxLineAlpha * CONNECTION_LINE_COLOR.a;
            compor(compositedGraphics, vec4(CONNECTION_LINE_COLOR.rgb * finalAlpha, finalAlpha));
        }
    }
    float maxMarkerAlpha = 0.0;
    if (MARKER_ENABLED != 0) {
        ivec2 listaDeCaixas = ivec2(texelFetch(uBlocos, bloco, 0).xy);
        for (int k = 0; k < listaDeCaixas.y; k++) {
            maxMarkerAlpha = max(maxMarkerAlpha, drawCenterMarkerAA(currentPos, centro(caixaDoBloco(listaDeCaixas, k)), MARKER_TYPE));
        }
    }
    if (maxMarkerAlpha > 0.0) {
        float finalAlpha = maxMarkerAlpha * MARKER_COLOR.a;
        compor(compositedGraphics, vec4(MARKER_COLOR.rgb * finalAlpha, finalAlpha));
    }
    vec4 bboxText = renderBBoxCoordinates(uv, ivec2(texelFetch(uBlocos, bloco, 0).xy));
    if (bboxText.a > 0.0) {
        compor(compositedGraphics, bboxText);
    }

    if (compositedGraphics.a > 0.0) {
        if (alphaLayerMode != 0) {
            colourOut = compositedGraphics;
        } else {
            colourOut = vec4(mix(colourOut.rgb, compositedGraphics.rgb / max(0.001, compositedGraphics.a), compositedGraphics.a), 1.0);
        }
    } else if (alphaLayerMode == 0) {
        colourOut.a = 1.0;
    }
    // O plugin entrega a cor reta (frag16: rgb / a) e o AE guarda; aqui o buffer é pré-multiplicado: com alfa 1 é a
    // mesma cor, e no Alpha Layer a pré-multiplicada já é a do `compositedGraphics`.
    fragColor = clamp(colourOut, 0.0, 1.0);
}
