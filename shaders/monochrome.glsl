void main() {
    vec3 c = textureLod(u_tex, v_uv, 0.0).rgb;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    l = clamp((l - 0.5) * 1.12 + 0.5, 0.0, 1.0);
    o = vec4(vec3(l), 1.0);
}
