void main() {
    vec3 c  = textureLod(u_tex, v_uv, 0.0).rgb;
    vec3 n  = textureLod(u_tex, v_uv + vec2(0.0, u_rcp.y), 0.0).rgb;
    vec3 s  = textureLod(u_tex, v_uv - vec2(0.0, u_rcp.y), 0.0).rgb;
    vec3 e  = textureLod(u_tex, v_uv + vec2(u_rcp.x, 0.0), 0.0).rgb;
    vec3 w  = textureLod(u_tex, v_uv - vec2(u_rcp.x, 0.0), 0.0).rgb;
    vec3 mn = min(c, min(min(n, s), min(e, w)));
    vec3 mx = max(c, max(max(n, s), max(e, w)));
    vec3 amp = clamp(min(mn, 2.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0);
    amp = sqrt(amp);
    vec3 wt = -amp * 0.16;
    vec3 res = clamp((c + (n + s + e + w) * wt) / (1.0 + 4.0 * wt), 0.0, 1.0);
    o = vec4(res, 1.0);
}
