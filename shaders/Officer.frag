in vec3 worldPosition;
in vec3 normal;
in vec3 texel;
in float fogDepth;
out vec4 colour;
uniform sampler2DArray pictures;
void main() {
    if (texel.z < -0.5) {
        // A soft patch of shade under the feet.
        float edge = 1.0 - smoothstep(0.2, 1.0, length(texel.xy));
        colour = vec4(0.0, 0.0, 0.0, 0.55 * edge);
        return;
    }
    vec4 paint = texture(pictures, texel);
    if (paint.a < 0.5) discard;
    vec3 n = normalize(normal);
    float shade = 0.62 + 0.38 * max(dot(n, normalize(vec3(0.35, 0.85, 0.4))), 0.0);
    vec3 lit = paint.rgb * (shade * sceneLight + 1.4 * HeadlightContribution(worldPosition, n));
    colour = vec4(ApplyTrackFog(lit, fogDepth), 1.0);
}
