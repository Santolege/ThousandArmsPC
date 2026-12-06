void main() {
    vec3 c = textureLod(u_tex, v_uv, 0.0).rgb;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    vec3 warm = c * vec3(1.07, 1.01, 0.90) + vec3(0.02, 0.008, -0.015);
    warm = mix(vec3(l * 1.02, l * 0.98, l * 0.90), warm, 1.12);
    o = vec4(clamp(warm, 0.0, 1.0), 1.0);
}
