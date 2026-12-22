vec3 limitBayerHighlights(vec3 linearRgb, vec3 peaks, vec3 gains) {
    vec3 balanced = linearRgb * gains;
    float rawPeak = max(peaks.r, max(peaks.g, peaks.b));
    // Match the CPU renderer. Require bright samples in all three white-balanced
    // channels so clipping in a strongly coloured subject does not remove its colour.
    float commonWhite = min(gains.r, min(gains.g, gains.b));
    vec3 balancedPeaks = peaks * gains;
    float lowestPeak = min(balancedPeaks.r, min(balancedPeaks.g, balancedPeaks.b));
    float highlight = min(rawPeak, lowestPeak / commonWhite);
    float strength = smoothstep(0.90, 0.95, highlight);
    vec3 limited = min(balanced, vec3(commonWhite * rawPeak));
    float neutral = (limited.r + limited.g + limited.b) / 3.0;
    return mix(balanced, vec3(neutral), strength);
}

float encodeBayerTransferChannel(float value, int transfer) {
    value = clamp(value, 0.0, 1.0);
    if (transfer == 1) return pow(value, 1.0 / 2.19921875);
    if (transfer == 2)
        return value <= 0.0181 ? 4.5 * value : 1.0993 * pow(value, 1.0 / 2.2) - 0.0993;
    return value <= 0.0031308 ? 12.92 * value
                              : 1.055 * pow(value, 1.0 / 2.4) - 0.055;
}

// Mirrors encodeBayerDisplayRgb() in core/bayer_image_renderer.cpp so GPU display,
// CPU fallback, pixel probe, and histogram stay aligned across wide-gamut displays.
vec3 encodeBayerDisplay(vec3 srgbLinear, mat3 displayGamut, float displayGamma,
                        vec4 displayColorParams) {
    vec3 displayLinear = clamp(displayGamut * clamp(srgbLinear, 0.0, 1.0), 0.0, 1.0);
    if (displayColorParams.y > 0.5 && abs(displayGamma - 2.2) < 0.001) {
        int transfer = int(round(displayColorParams.x));
        return vec3(encodeBayerTransferChannel(displayLinear.r, transfer),
                    encodeBayerTransferChannel(displayLinear.g, transfer),
                    encodeBayerTransferChannel(displayLinear.b, transfer));
    }
    return pow(displayLinear, vec3(1.0 / max(displayGamma, 0.001)));
}
