uniform sampler2D sunTexture;
in vec2 sunUV;
out vec4 colour;
void main() { colour=texture(sunTexture,sunUV);
    // Only the bright disc goes past white, not its soft halo.
    float peak=max(colour.r,max(colour.g,colour.b))*colour.a;
    colour.rgb*=mix(1.0,highlightBoost,smoothstep(0.6,1.0,peak)); }
