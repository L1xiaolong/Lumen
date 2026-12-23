#version 440
#extension GL_GOOGLE_include_directive : require

#include "bayer_highlights.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D primaryRawTexture;
layout(binding = 2) uniform sampler2D candidateRawTexture;
layout(std140, binding = 3) uniform PrimaryBayerParameters {
    vec4 primaryImageAndStorage;
    vec4 primaryLayoutFlags;
    vec4 primaryLevelsAndGamma;
    vec4 primaryWhiteBalance;
    mat3 primaryColorCorrection;
    mat3 primaryDisplayGamut;
    vec4 primaryDisplayColorParams;
    vec4 primaryChannelBlackOffsets;
};
layout(std140, binding = 4) uniform CandidateBayerParameters {
    vec4 candidateImageAndStorage;
    vec4 candidateLayoutFlags;
    vec4 candidateLevelsAndGamma;
    vec4 candidateWhiteBalance;
    mat3 candidateColorCorrection;
    mat3 candidateDisplayGamut;
    vec4 candidateDisplayColorParams;
    vec4 candidateChannelBlackOffsets;
};
layout(std140, binding = 5) uniform CompareParameters {
    vec4 compareParams;       // mode, split position, devicePixelRatio, unused
    vec4 comparisonTransform; // reserved
};

int primaryByteAt(int byteX, int y) {
    return int(round(texelFetch(primaryRawTexture, ivec2(byteX, y), 0).r * 255.0));
}

int candidateByteAt(int byteX, int y) {
    return int(round(texelFetch(candidateRawTexture, ivec2(byteX, y), 0).r * 255.0));
}

int unpackPrimary(ivec2 pixel) {
    int format = int(round(primaryImageAndStorage.w));
    if (format == 0) {
        int group = (pixel.x / 4) * 5;
        int lane = pixel.x % 4;
        return (primaryByteAt(group + lane, pixel.y) << 2) |
               ((primaryByteAt(group + 4, pixel.y) >> (lane * 2)) & 3);
    }
    if (format == 1) {
        int group = (pixel.x / 2) * 3;
        int lane = pixel.x % 2;
        return (primaryByteAt(group + lane, pixel.y) << 4) |
               ((primaryByteAt(group + 2, pixel.y) >> (lane * 4)) & 15);
    }
    int value;
    if (format == 3) {
        value = int(round(texelFetch(primaryRawTexture, pixel, 0).r * 65535.0));
    } else if (format == 4) {
        vec2 pair = texelFetch(primaryRawTexture, pixel, 0).rg;
        int first = int(round(pair.r * 255.0));
        int second = int(round(pair.g * 255.0));
        value = primaryLayoutFlags.y > 0.5 ? (first | (second << 8)) : ((first << 8) | second);
    } else {
        int offset = pixel.x * 2;
        int first = primaryByteAt(offset, pixel.y);
        int second = primaryByteAt(offset + 1, pixel.y);
        value = primaryLayoutFlags.y > 0.5 ? (first | (second << 8)) : ((first << 8) | second);
    }
    int validBits = int(round(primaryLayoutFlags.w));
    if (validBits < 16) {
        value = primaryLayoutFlags.z > 0.5 ? value >> (16 - validBits)
                                           : value & ((1 << validBits) - 1);
    }
    return value;
}

int unpackCandidate(ivec2 pixel) {
    int format = int(round(candidateImageAndStorage.w));
    if (format == 0) {
        int group = (pixel.x / 4) * 5;
        int lane = pixel.x % 4;
        return (candidateByteAt(group + lane, pixel.y) << 2) |
               ((candidateByteAt(group + 4, pixel.y) >> (lane * 2)) & 3);
    }
    if (format == 1) {
        int group = (pixel.x / 2) * 3;
        int lane = pixel.x % 2;
        return (candidateByteAt(group + lane, pixel.y) << 4) |
               ((candidateByteAt(group + 2, pixel.y) >> (lane * 4)) & 15);
    }
    int value;
    if (format == 3) {
        value = int(round(texelFetch(candidateRawTexture, pixel, 0).r * 65535.0));
    } else if (format == 4) {
        vec2 pair = texelFetch(candidateRawTexture, pixel, 0).rg;
        int first = int(round(pair.r * 255.0));
        int second = int(round(pair.g * 255.0));
        value = candidateLayoutFlags.y > 0.5 ? (first | (second << 8)) : ((first << 8) | second);
    } else {
        int offset = pixel.x * 2;
        int first = candidateByteAt(offset, pixel.y);
        int second = candidateByteAt(offset + 1, pixel.y);
        value = candidateLayoutFlags.y > 0.5 ? (first | (second << 8)) : ((first << 8) | second);
    }
    int validBits = int(round(candidateLayoutFlags.w));
    if (validBits < 16) {
        value = candidateLayoutFlags.z > 0.5 ? value >> (16 - validBits)
                                             : value & ((1 << validBits) - 1);
    }
    return value;
}

int cfaChannel(ivec2 pixel, int pattern, int blockSize) {
    bool evenX = ((pixel.x / blockSize) & 1) == 0;
    bool evenY = ((pixel.y / blockSize) & 1) == 0;
    if (pattern == 0) {
        return evenY ? (evenX ? 0 : 1) : (evenX ? 1 : 2);
    }
    if (pattern == 1) {
        return evenY ? (evenX ? 1 : 0) : (evenX ? 2 : 1);
    }
    if (pattern == 2) {
        return evenY ? (evenX ? 1 : 2) : (evenX ? 0 : 1);
    }
    return evenY ? (evenX ? 2 : 1) : (evenX ? 1 : 0);
}

vec2 sourceUvForOrientation(vec2 displayUv, float orientation) {
    int value = int(round(orientation));
    if (value == 1) {
        return vec2(displayUv.y, 1.0 - displayUv.x);
    }
    if (value == 2) {
        return vec2(1.0 - displayUv.x, 1.0 - displayUv.y);
    }
    if (value == 3) {
        return vec2(1.0 - displayUv.y, displayUv.x);
    }
    return displayUv;
}

ivec2 primaryPixel(vec2 displayUv) {
    ivec2 size = ivec2(round(primaryImageAndStorage.xy));
    vec2 sourceUv = sourceUvForOrientation(displayUv, primaryLevelsAndGamma.w);
    return clamp(ivec2(floor(sourceUv * vec2(size))), ivec2(0), size - ivec2(1));
}

ivec2 candidatePixel(vec2 displayUv) {
    ivec2 size = ivec2(round(candidateImageAndStorage.xy));
    vec2 sourceUv = sourceUvForOrientation(displayUv, candidateLevelsAndGamma.w);
    return clamp(ivec2(floor(sourceUv * vec2(size))), ivec2(0), size - ivec2(1));
}

float primaryDisplayValue(ivec2 pixel) {
    int blockSize = max(int(round(primaryImageAndStorage.z)), 1);
    int siteIndex = (((pixel.y / blockSize) & 1) << 1) | ((pixel.x / blockSize) & 1);
    float offset = siteIndex == 0 ? primaryChannelBlackOffsets.x
                 : siteIndex == 1 ? primaryChannelBlackOffsets.y
                 : siteIndex == 2 ? primaryChannelBlackOffsets.z
                                  : primaryChannelBlackOffsets.w;
    float black = primaryLevelsAndGamma.x + offset;
    return clamp((float(unpackPrimary(pixel)) - black) /
                 max(primaryLevelsAndGamma.y - black, 1.0), 0.0, 1.0);
}

float candidateDisplayValue(ivec2 pixel) {
    int blockSize = max(int(round(candidateImageAndStorage.z)), 1);
    int siteIndex = (((pixel.y / blockSize) & 1) << 1) | ((pixel.x / blockSize) & 1);
    float offset = siteIndex == 0 ? candidateChannelBlackOffsets.x
                 : siteIndex == 1 ? candidateChannelBlackOffsets.y
                 : siteIndex == 2 ? candidateChannelBlackOffsets.z
                                  : candidateChannelBlackOffsets.w;
    float black = candidateLevelsAndGamma.x + offset;
    return clamp((float(unpackCandidate(pixel)) - black) /
                 max(candidateLevelsAndGamma.y - black, 1.0), 0.0, 1.0);
}

vec3 primaryDisplayRgb(vec2 displayUv) {
    ivec2 size = ivec2(round(primaryImageAndStorage.xy));
    ivec2 center = primaryPixel(displayUv);
    if (primaryWhiteBalance.w < 0.5) {
        int validBits = int(round(primaryLayoutFlags.w));
        float encoded = float(unpackPrimary(center)) / float((1 << validBits) - 1);
        if (primaryWhiteBalance.w < -0.5) return vec3(encoded);
        int channel = cfaChannel(center, int(round(primaryLayoutFlags.x)),
                                 int(round(primaryImageAndStorage.z)));
        return vec3(channel == 0 ? encoded : 0.0,
                    channel == 1 ? encoded : 0.0,
                    channel == 2 ? encoded : 0.0);
    }
    vec3 sums = vec3(0.0);
    vec3 peaks = vec3(0.0);
    vec3 counts = vec3(0.0);
    int radius = int(round(primaryImageAndStorage.z));
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (abs(dx) > radius || abs(dy) > radius) continue;
            ivec2 pixel = clamp(center + ivec2(dx, dy), ivec2(0), size - ivec2(1));
            int channel = cfaChannel(pixel, int(round(primaryLayoutFlags.x)), radius);
            float sampleValue = primaryDisplayValue(pixel);
            if (channel == 0) {
                peaks.x = max(peaks.x, sampleValue);
                sums.x += sampleValue;
                counts.x += 1.0;
            } else if (channel == 1) {
                peaks.y = max(peaks.y, sampleValue);
                sums.y += sampleValue;
                counts.y += 1.0;
            } else {
                peaks.z = max(peaks.z, sampleValue);
                sums.z += sampleValue;
                counts.z += 1.0;
            }
        }
    }
    vec3 balanced = limitBayerHighlights(sums / max(counts, vec3(1.0)), peaks, primaryWhiteBalance.rgb);
    vec3 corrected = clamp(primaryColorCorrection * balanced, 0.0, 1.0);
    return encodeBayerDisplay(corrected, primaryDisplayGamut, primaryLevelsAndGamma.z,
                              primaryDisplayColorParams);
}

vec3 candidateDisplayRgb(vec2 displayUv) {
    ivec2 size = ivec2(round(candidateImageAndStorage.xy));
    ivec2 center = candidatePixel(displayUv);
    if (candidateWhiteBalance.w < 0.5) {
        int validBits = int(round(candidateLayoutFlags.w));
        float encoded = float(unpackCandidate(center)) / float((1 << validBits) - 1);
        if (candidateWhiteBalance.w < -0.5) return vec3(encoded);
        int channel = cfaChannel(center, int(round(candidateLayoutFlags.x)),
                                 int(round(candidateImageAndStorage.z)));
        return vec3(channel == 0 ? encoded : 0.0,
                    channel == 1 ? encoded : 0.0,
                    channel == 2 ? encoded : 0.0);
    }
    vec3 sums = vec3(0.0);
    vec3 peaks = vec3(0.0);
    vec3 counts = vec3(0.0);
    int radius = int(round(candidateImageAndStorage.z));
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (abs(dx) > radius || abs(dy) > radius) continue;
            ivec2 pixel = clamp(center + ivec2(dx, dy), ivec2(0), size - ivec2(1));
            int channel = cfaChannel(pixel, int(round(candidateLayoutFlags.x)), radius);
            float sampleValue = candidateDisplayValue(pixel);
            if (channel == 0) {
                peaks.x = max(peaks.x, sampleValue);
                sums.x += sampleValue;
                counts.x += 1.0;
            } else if (channel == 1) {
                peaks.y = max(peaks.y, sampleValue);
                sums.y += sampleValue;
                counts.y += 1.0;
            } else {
                peaks.z = max(peaks.z, sampleValue);
                sums.z += sampleValue;
                counts.z += 1.0;
            }
        }
    }
    vec3 balanced = limitBayerHighlights(sums / max(counts, vec3(1.0)), peaks, candidateWhiteBalance.rgb);
    vec3 corrected = clamp(candidateColorCorrection * balanced, 0.0, 1.0);
    return encodeBayerDisplay(corrected, candidateDisplayGamut, candidateLevelsAndGamma.z,
                              candidateDisplayColorParams);
}

void main() {
    int mode = int(compareParams.x + 0.5);
    float dpr = max(compareParams.z, 1.0);
    if (mode != 0) {
        float seamDistance = mode == 1 ? abs(uv.x - compareParams.y) / max(fwidth(uv.x), 0.000001)
                                       : abs(uv.y - compareParams.y) / max(fwidth(uv.y), 0.000001);
        if (seamDistance <= dpr) {
            fragColor = vec4(1.0);
            return;
        }
    }

    // Evaluate only the visible side of the split divider so each fragment pays
    // for one sensor unpack/demosaic instead of unconditionally running both.
    bool useCandidate = (mode == 1 && uv.x > compareParams.y) ||
                        (mode == 2 && uv.y > compareParams.y);
    vec4 source;
    if (useCandidate) {
        vec2 candidateUv = uv * comparisonTransform.xy + comparisonTransform.zw;
        bool candidateInside = all(greaterThanEqual(candidateUv, vec2(0.0))) &&
                               all(lessThanEqual(candidateUv, vec2(1.0)));
        source = candidateInside ? vec4(candidateDisplayRgb(candidateUv), 1.0) : vec4(0.0);
    } else {
        source = vec4(primaryDisplayRgb(uv), 1.0);
    }

    vec2 cell = floor(gl_FragCoord.xy / (10.0 * dpr));
    float checker = mod(cell.x + cell.y, 2.0);
    vec3 background = mix(vec3(0.20), vec3(0.28), checker);
    fragColor = vec4(mix(background, source.rgb, source.a), 1.0);
}
