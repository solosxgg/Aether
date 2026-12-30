// Os quatro pesos da B-spline cubica para o pixel p e o primeiro ponto da grade (com 4 de folga na borda) que eles tomam.
int spline(int p, int grade, out vec4 w) {
    float c = (float(p) + 0.5) / float(grade) + 3.5;
    float b = floor(c);
    float f = c - b;
    float g = 1.0 - f;
    w = vec4(g * g * g, (3.0 * f - 6.0) * f * f + 4.0, (3.0 * g - 6.0) * g * g + 4.0, f * f * f) / 6.0;
    return int(b) - 1;
}
