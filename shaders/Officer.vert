layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec3 vertexTexture; // u, v, picture; picture -1 is the shadow on the ground
out vec3 worldPosition;
out vec3 normal;
out vec3 texel;
out float fogDepth;
uniform mat4 viewProjection;
uniform mat4 view;
uniform mat4 model;
void main() {
    vec4 world = model * vec4(vertexPosition, 1.0);
    worldPosition = world.xyz;
    normal = mat3(model) * vertexNormal;
    texel = vertexTexture;
    gl_Position = viewProjection * world;
    fogDepth = -(view * world).z;
}
