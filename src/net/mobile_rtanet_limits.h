#pragma once
#include <cstddef>

namespace rta::net {
inline constexpr std::size_t mobile_body_limit = 16 * 1024;
inline constexpr std::size_t mobile_rtanet_batch_limit = 64 * 1024;
inline constexpr char mobile_rtanet_frames_route[] = "/api/mobile/v1/rtanet/frames";
inline constexpr char mobile_rlnet_frames_route[] = "/api/mobile/v1/rlnet/frames";
}
