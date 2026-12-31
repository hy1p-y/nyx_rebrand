#include <cstdint>

// Free Fire 1.135.1 armeabi-v7a (32-bit): COW.GamePlay.Player ITransformNode fields.
// 32-bit block 0x4d8..0x524 (20 slots) maps 1:1 onto the arm64 always-populated block
// 0x718..0x7B0: same metadata field order, pointer width 4.
// Provisional - confirm geometrically once the 32-bit guest is live (head ~1.5-1.8 m above root).
uintptr_t Head = 0x4DC;           // arm64 0x720 (index 1)
uintptr_t Root = 0x4F0;           // arm64 0x748 (index 6)
uintptr_t Neck = 0x4E4;           // arm64 0x730 (index 3)
uintptr_t Hip = 0x4E0;            // arm64 0x728 (index 2)
uintptr_t RightShoulder = 0x514;  // arm64 0x790 (index 15)
uintptr_t LeftShoulder = 0x510;   // arm64 0x788 (index 14)
uintptr_t RightElbow = 0x520;     // arm64 0x7A8 (index 18)
uintptr_t LeftElbow = 0x524;      // arm64 0x7B0 (index 19)
uintptr_t RightWrist = 0x51C;     // arm64 0x798 (index 17)
uintptr_t LeftWrist = 0x518;      // arm64 0x7A0 (index 16)
uintptr_t RightFoot = 0x4FC;      // arm64 0x760 (index 9)
uintptr_t LeftFoot = 0x4F8;       // arm64 0x758 (index 8)
