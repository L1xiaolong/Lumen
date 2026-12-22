#version 440

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D imageTexture;
layout(binding = 2) uniform sampler2D comparisonTexture;
layout(binding = 4) uniform sampler2D imageDetail;
layout(binding = 5) uniform sampler2D comparisonDetail;
layout(std140, binding = 3) uniform CompareParameters {
    vec4 compareParams;
    vec4 comparisonTransform;
    vec4 imageDetailRect;
    vec4 comparisonDetailRect;
};

bool inside(vec2 point) {
    return all(greaterThanEqual(point, vec2(0.0))) && all(lessThanEqual(point, vec2(1.0)));
}

vec4 sampleImage(sampler2D overview, sampler2D detail, vec4 region, vec2 point) {
    vec2 detailUv = (point - region.xy) / max(region.zw, vec2(0.000001));
    return region.z > 0.0 && inside(detailUv) ? texture(detail, detailUv) : texture(overview, point);
}

void main() {
    vec4 source = sampleImage(imageTexture, imageDetail, imageDetailRect, uv);
    vec2 comparisonUv = uv * comparisonTransform.xy + comparisonTransform.zw;
    vec4 comparison = inside(comparisonUv)
        ? sampleImage(comparisonTexture, comparisonDetail, comparisonDetailRect, comparisonUv) : vec4(0.0);
    int mode = int(compareParams.x + 0.5);
    if (mode == 1) {
        source = uv.x <= compareParams.y ? source : comparison;
    } else if (mode == 2) {
        source = uv.y <= compareParams.y ? source : comparison;
    }
    float dpr = max(compareParams.z, 1.0);
    float seamDistance = mode == 1 ? abs(uv.x - compareParams.y) / max(fwidth(uv.x), 0.000001)
                                   : abs(uv.y - compareParams.y) / max(fwidth(uv.y), 0.000001);
    if (mode != 0 && seamDistance <= dpr) {
        fragColor = vec4(1.0);
        return;
    }
    vec2 cell = floor(gl_FragCoord.xy / (10.0 * dpr));
    float checker = mod(cell.x + cell.y, 2.0);
    vec3 background = mix(vec3(0.20), vec3(0.28), checker);
    fragColor = vec4(mix(background, source.rgb, source.a), 1.0);
}
