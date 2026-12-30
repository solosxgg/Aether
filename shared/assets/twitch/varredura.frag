// Um passo da soma acumulada (Hillis–Steele): v[i] + v[i − passo], ao longo de x (uEixo 0) ou de y (uEixo 1).
uniform int uPasso;
uniform int uEixo;
uniform int uBloco;           // > 0: a soma recomeça a cada uBloco texels no eixo (raios em colunas)
void main() {
    ivec2 q = aqui();
    vec4 v = texelFetch(uEntrada, q, 0);
    ivec2 a = uEixo == 0 ? ivec2(q.x - uPasso, q.y) : ivec2(q.x, q.y - uPasso);
    int i = uEixo == 0 ? q.x : q.y;
    bool dentro = uBloco > 0 ? (i % uBloco) - uPasso >= 0 : i - uPasso >= 0;
    if (dentro) v += texelFetch(uEntrada, a, 0);
    fragColor = v;
}
