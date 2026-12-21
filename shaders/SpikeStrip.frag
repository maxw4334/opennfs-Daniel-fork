in vec3 worldPosition;
in vec3 normal;
in vec3 paint;
in float fogDepth;
out vec4 colour;
void main() {
    // Steel glints back at the lamps that light it, so a driver at night sees it as early as the road.
    vec3 lit = paint * (0.75 * sceneLight + 0.25 * sceneLight * max(normal.y, 0.0) + 1.6 * HeadlightContribution(worldPosition, vec3(0.0)));
    colour = vec4(ApplyTrackFog(lit, fogDepth), 1.0);
}
