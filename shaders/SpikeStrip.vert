layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec3 vertexColour;
out vec3 worldPosition;
out vec3 normal;
out vec3 paint;
out float fogDepth;
uniform mat4 viewProjection;
uniform mat4 view;
void main() {
    worldPosition = vertexPosition;
    normal = vertexNormal;
    paint = vertexColour;
    gl_Position = viewProjection * vec4(vertexPosition, 1.0);
    fogDepth = -(view * vec4(vertexPosition, 1.0)).z;
}
