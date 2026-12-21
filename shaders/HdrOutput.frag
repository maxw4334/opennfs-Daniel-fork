// The finished frame, interface included, holds display-gamma colours where 1.0 is ordinary white and lamps, sun
// and sparks go above it. Windows composes scRGB: linear light, 1.0 = 80 nits.
in vec2 uv;
in vec2 screen; // 0..1 from the top left, whichever way up the output is
out vec4 colour;
uniform sampler2D frame;
uniform float paperWhite;  // nits of ordinary white
uniform float peakWhite;   // nits the screen can reach
uniform float blackLevel;  // added to the darkest shades, fading out toward white
uniform int pattern;       // calibration: 0 none, 1 peak, 2 paper white, 3 black
uniform vec4 patternArea;  // left, top, right, bottom
uniform float aspect;
uniform bool sdrPreview;   // squeeze the same picture into an SDR image, for checks

vec3 Light(vec3 encoded) {
    encoded = max(encoded, vec3(0.0));
    vec3 fade = 1.0 - min(encoded, vec3(1.0));
    encoded = max(encoded + blackLevel * fade * fade * fade, vec3(0.0));
    // Plain 2.2 gamma, like the monitors the game was made for. Windows shows SDR games with a curve that lifts
    // near-black, which is what turns night races grey on an HDR desktop.
    return pow(encoded, vec3(2.2)) * paperWhite;
}

// Nits of the calibration picture at p, 0..1 inside its area.
vec3 Pattern(vec2 p) {
    if (pattern == 1) {
        // A square at the chosen peak on a field brighter than any screen: they merge once the setting reaches
        // what the screen can show.
        vec2 from = abs(p - 0.5) * vec2((patternArea.z - patternArea.x) / (patternArea.w - patternArea.y) * aspect, 1.0);
        return vec3(max(from.x, from.y) < 0.22 ? peakWhite : 10000.0);
    }
    if (pattern == 2) {
        // A printed page on a mid-grey desk, with a strip of highlight beside it for comparison.
        if (p.x > 0.84 && p.x < 0.96 && p.y > 0.1 && p.y < 0.9) return vec3(peakWhite);
        if (p.x < 0.12 || p.x > 0.76 || p.y < 0.06 || p.y > 0.94) return Light(vec3(0.42));
        float line = fract((p.y - 0.06) / 0.88 * 11.0);
        bool ink = line > 0.4 && line < 0.6 && p.x > 0.18 && p.x < (fract(floor((p.y - 0.06) / 0.88 * 11.0) * 0.37) * 0.2 + 0.5);
        return Light(vec3(ink ? 0.12 : 1.0));
    }
    // Seven bars on black, the first barely above it.
    float bar = p.x * 7.0;
    bool inside = fract(bar) > 0.15 && fract(bar) < 0.85 && p.y > 0.15 && p.y < 0.85;
    return Light(vec3(inside ? 0.02 * (floor(bar) + 1.0) : 0.0));
}

void main() {
    vec3 encoded = texture(frame, uv).rgb;
    // A float target keeps what an 8-bit one would have clamped away.
    if (any(isnan(encoded)) || any(isinf(encoded))) encoded = vec3(0.0);
    vec3 nits = Light(encoded);
    vec2 p = (screen - patternArea.xy) / max(patternArea.zw - patternArea.xy, vec2(1e-4));
    if (pattern != 0 && all(greaterThanEqual(p, vec2(0.0))) && all(lessThan(p, vec2(1.0)))) nits = Pattern(p);
    else {
        // Roll off smoothly from half of the headroom instead of clipping, scaling all channels alike to keep hue.
        float brightest = max(nits.r, max(nits.g, nits.b));
        float knee = paperWhite + (peakWhite - paperWhite) * 0.5;
        if (brightest > knee) {
            float room = max(peakWhite - knee, 1.0);
            nits *= (knee + room * (1.0 - exp(-(brightest - knee) / room))) / brightest;
        }
    }
    colour = sdrPreview ? vec4(pow(min(nits / 1000.0, vec3(1.0)), vec3(1.0 / 2.2)), 1.0) : vec4(nits / 80.0, 1.0);
}
