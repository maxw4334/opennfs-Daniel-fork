// This file is prepended onto every GLSL shader to enable sharing of data between C++ and OpenGL
#pragma once

#define MAX_CAR_CONTRIB_LIGHTS 10
#define MAX_TRACK_CONTRIB_LIGHTS 20
#define MAX_SPOTLIGHTS 16
#define CSM_NUM_CASCADES 3

#ifndef __cplusplus
uniform bool fogEnabled;
uniform vec3 fogColour;
uniform float fogTable[64];

// Written once per frame by src/Renderer/SceneUniforms.cpp (binding 0).
layout(std140) uniform SceneLighting {
    float sceneLight;     // brightness of unlit scenery at night, 1 by day
    float highlightBoost; // how far light sources may exceed white, 1 on SDR screens
    float headlightCount;
    float sceneLightingPadding;
    vec4 headlightPosition[MAX_SPOTLIGHTS];  // w: cosine of the inner cone
    vec4 headlightDirection[MAX_SPOTLIGHTS]; // w: cosine of the outer cone
    vec4 headlightColour[MAX_SPOTLIGHTS];
};

// Darken night scenery but leave what is itself a light (lit windows, lamp pools, neon) as bright as authored,
// or brighter where the screen can show it.
vec3 NightTone(vec3 inputColour) {
    if (sceneLight >= 1.0) return inputColour;
    float peak = max(inputColour.r, max(inputColour.g, inputColour.b));
    return inputColour * mix(sceneLight, 1.0, smoothstep(0.35, 0.75, peak)) *
           mix(1.0, highlightBoost, smoothstep(0.6, 1.0, peak));
}

// Light from every nearby car's headlights at a point. Pass a zero normal for surfaces lit from any side.
vec3 HeadlightContribution(vec3 position, vec3 normal) {
    vec3 total = vec3(0.0);
    for (int i = 0; i < int(headlightCount); ++i) {
        vec3 toPoint = position - headlightPosition[i].xyz;
        float distance = length(toPoint);
        vec3 ray = toPoint / max(distance, 0.001);
        float theta = dot(ray, normalize(headlightDirection[i].xyz));
        float cone = clamp((theta - headlightDirection[i].w) / (headlightPosition[i].w - headlightDirection[i].w), 0.0, 1.0);
        if (cone <= 0.0) continue;
        // Reaches about 60 m: a third of full strength at 20 m, a tenth at 50 m.
        float attenuation = 1.0 / (1.0 + 0.02 * distance + 0.004 * distance * distance);
        float facing = dot(normal, normal) > 0.0 ? 0.25 + 0.75 * max(dot(normal, -ray), 0.0) : 1.0;
        total += cone * cone * attenuation * facing * headlightColour[i].rgb;
    }
    // Several cars behind must not add up to daylight.
    return 0.75 * total / (1.0 + 0.45 * max(total.r, max(total.g, total.b)));
}

vec3 ApplyTrackFog(vec3 inputColour, float depth) {
    if (!fogEnabled) return inputColour;
    // The original Glide table has four reciprocal-depth intervals per power
    // of two. Interpolate its byte entries in that coordinate, not linearly in W.
    float w=max(depth,1.0);
    float exponent=floor(log2(w));
    float coordinate=clamp(exponent*4.0 + 8.0 - 8.0*exp2(exponent)/w,0.0,63.0);
    int index=int(floor(coordinate));
    float amount=mix(fogTable[index],fogTable[min(index+1,63)],fract(coordinate));
    return mix(inputColour,fogColour*sceneLight,amount);
}
#endif
