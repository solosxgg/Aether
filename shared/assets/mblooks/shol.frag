// Shoulder (`shol`, linear): FXKernel_Shoulder
//   y = (c - f0) * f2
//   s = y >= 0 ? y / (1 + y) : y
//   out = ((s - y) * f3 + y) * f1 + f0
uniform vec4 uF;
out vec4 fragColor;

void main() {
    vec4 px = texelFetch(uEntrada, pxMemoria(), 0);
    vec3 y = (px.rgb - uF.x) * uF.z;
    vec3 s = mix(y * (1.0 / (y + 1.0)), y, lessThan(y, vec3(0.0)));
    fragColor = vec4(meia(((s - y) * uF.w + y) * uF.y + uF.x), px.a);
}
