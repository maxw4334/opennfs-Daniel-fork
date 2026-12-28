// Input vertex data, different for all executions of this shader.
layout(location = 0) in vec3 vertexPosition_modelspace;
layout(location = 1) in vec2 vertexUV;

// Output data ; will be interpolated for each fragment.
out vec2 UV;

// Values that stay constant for the whole mesh.
uniform mat4 projectionMatrix, viewMatrix;
uniform vec3 billboardPos; // Position of the center of the billboard

uniform float glowSize;             // Its width in metres

void main(){
    // Facing the camera and as large as it is far away, but never less than a glint nor so near as to fill the view.
    vec4 centre = viewMatrix * vec4(billboardPos, 1.0);
    float reach = clamp(glowSize * 0.5, 0.004 * -centre.z, 0.12 * max(-centre.z, 0.01));
    gl_Position = projectionMatrix * vec4(centre.xyz + vec3(vertexPosition_modelspace.xy * reach, 0.0), 1.0);
    UV = vertexUV;
}
