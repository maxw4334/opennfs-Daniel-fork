// Interpolated values from the vertex shaders
in vec2 UV;

// Ouput data
out vec4 color;

// Values that stay constant for the whole mesh.
uniform sampler2D boardTextureSampler;
uniform vec4 lightColour;

void main(){
    vec4 lightTexColour = texture( boardTextureSampler, UV ).rgba;

    // Light is added to what is behind it: the sprite's dark surround must not show as a grey disc.
    color = vec4(lightTexColour.rgb * lightColour.rgb * (lightTexColour.a * lightColour.a * highlightBoost), 0.0);
}
