// Optional offline reference for the two SSE sequences in the saved math table.
// Only called by the lane diagnostic with nonnegative, finite squared distances.
#include <xmmintrin.h>

extern "C" __declspec(dllexport) float list_distance(float square) {
    if (square == 0.0f) return 0.0f;
    const __m128 s = _mm_set_ss(square);
    const __m128 r = _mm_rsqrt_ss(s);
    const __m128 sr2 = _mm_mul_ss(_mm_mul_ss(s, r), r);
    const __m128 half_r = _mm_mul_ss(_mm_set_ss(0.5f), r);
    const __m128 refined = _mm_mul_ss(half_r, _mm_sub_ss(_mm_set_ss(3.0f), sr2));
    return _mm_cvtss_f32(_mm_mul_ss(s, refined));
}

extern "C" __declspec(dllexport) float segment_distance(float square) {
    if (square == 0.0f) return 0.0f;
    const __m128 s = _mm_set_ss(square);
    return _mm_cvtss_f32(_mm_mul_ss(s, _mm_rsqrt_ss(s)));
}
