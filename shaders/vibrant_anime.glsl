void main() {
    vec3 c = textureLod(u_tex, v_uv, 0.0).rgb;
    vec3 n = textureLod(u_tex, v_uv + vec2(0.0, u_rcp.y), 0.0).rgb;
    vec3 s = textureLod(u_tex, v_uv - vec2(0.0, u_rcp.y), 0.0).rgb;
    vec3 e = textureLod(u_tex, v_uv + vec2(u_rcp.x, 0.0), 0.0).rgb;
    vec3 w = textureLod(u_tex, v_uv - vec2(u_rcp.x, 0.0), 0.0).rgb;
    vec3 blur = 0.25 * (n + s + e + w);
    c = clamp(c + (c - blur) * 0.35, 0.0, 1.0);
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float sat = 1.28;
    c = mix(vec3(luma), c, sat);
    c = clamp((c - 0.5) * 1.08 + 0.5, 0.0, 1.0);
    o = vec4(c, 1.0);
}
