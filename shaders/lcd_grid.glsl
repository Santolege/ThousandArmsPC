void main() {
    vec3 c = textureLod(u_tex, v_uv, 0.0).rgb;
    vec2 cell = fract(v_uv * vec2(320.0, 240.0));
    float gx = smoothstep(0.0, 0.12, cell.x) * (1.0 - smoothstep(0.88, 1.0, cell.x));
    float gy = smoothstep(0.0, 0.12, cell.y) * (1.0 - smoothstep(0.88, 1.0, cell.y));
    float grid = mix(0.76, 1.05, gx * gy);
    vec3 sub = cell.x < 0.333 ? vec3(1.08, 0.96, 0.96)
             : cell.x < 0.666 ? vec3(0.96, 1.08, 0.96)
                              : vec3(0.96, 0.96, 1.08);
    o = vec4(clamp(c * grid * sub, 0.0, 1.0), 1.0);
}
