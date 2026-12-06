void main() {
    vec3 c = textureLod(u_tex, v_uv, 0.0).rgb;
    vec3 sep = vec3(
        dot(c, vec3(0.393, 0.769, 0.189)),
        dot(c, vec3(0.349, 0.686, 0.168)),
        dot(c, vec3(0.272, 0.534, 0.131))
    );
    o = vec4(clamp(mix(c, sep, 0.88), 0.0, 1.0), 1.0);
}
