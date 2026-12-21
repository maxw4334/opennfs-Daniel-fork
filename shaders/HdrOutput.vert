out vec2 uv;
out vec2 screen;
uniform bool flipVertically;
void main() {
    vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = flipVertically ? vec2(corner.x, 1.0 - corner.y) : corner;
    screen = vec2(uv.x, 1.0 - uv.y);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
