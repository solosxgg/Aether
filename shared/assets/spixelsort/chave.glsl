uniform int uTipo;             // Sort Type, de 0

/** O valor que ordena (0..1): Luma, Average, Min, Max, Red, Green, Blue, Hue, Saturation, Value. */
float chave(vec4 s) {
    vec3 c = uNormal ? s.rgb * s.a : s.rgb;
    float mx = max(max(c.r, c.g), c.b), mn = min(min(c.r, c.g), c.b), d = mx - mn;
    if (uTipo == 0) return dot(c, vec3(0.3125, 0.5, 0.1875));
    if (uTipo == 1) return (c.r + c.g + c.b) / 3.0;
    if (uTipo == 2) return mn;
    if (uTipo == 4) return c.r;
    if (uTipo == 5) return c.g;
    if (uTipo == 6) return c.b;
    if (uTipo == 8) return mx > 0.0 ? d / mx : 0.0;
    if (uTipo != 7) return mx;
    if (d <= 0.0) return 0.0;
    float h = mx == c.r ? (c.g - c.b) / d : (mx == c.g ? 2.0 + (c.b - c.r) / d : 4.0 + (c.r - c.g) / d);
    return (h < 0.0 ? h + 6.0 : h) / 6.0;
}
