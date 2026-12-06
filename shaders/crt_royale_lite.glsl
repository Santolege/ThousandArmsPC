void main() {
    vec2 uv = v_uv * 2.0 - 1.0;
    uv *= 1.0 + 0.025 * uv.yx * uv.yx;
    vec2 tc = uv * 0.5 + 0.5;
    if (tc.x < 0.0 || tc.x > 1.0 || tc.y < 0.0 || tc.y > 1.0) {
        o = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec3 c = textureLod(u_tex, tc, 0.0).rgb;
    vec3 glow = 0.25 * (
        textureLod(u_tex, tc + vec2(u_rcp.x * 1.5, 0.0), 0.0).rgb +
        textureLod(u_tex, tc - vec2(u_rcp.x * 1.5, 0.0), 0.0).rgb +
        textureLod(u_tex, tc + vec2(0.0, u_rcp.y * 1.5), 0.0).rgb +
        textureLod(u_tex, tc - vec2(0.0, u_rcp.y * 1.5), 0.0).rgb
    );
    float scan = 0.80 + 0.20 * cos(tc.y * 240.0 * 6.2831853);
    int px = int(gl_FragCoord.x) % 3;
    vec3 mask = px == 0 ? vec3(1.10, 0.94, 0.94)
              : px == 1 ? vec3(0.94, 1.10, 0.94)
                        : vec3(0.94, 0.94, 1.10);
    float vig = clamp(1.0 - 0.14 * dot(uv, uv), 0.0, 1.0);
    vec3 res = clamp((c * scan * mask + glow * 0.14) * vig * 1.08, 0.0, 1.0);
    o = vec4(res, 1.0);
}
