#pragma once
namespace SDK {
    class CameraComponent {
        char pad_0000[56]; // 0x0000
    public:
        Vec4 lookAngles;        // 0x0038
        Vec3 cameraPos;         // 0x0048
        Vec2 fov;               // 0x0054
        float nearClippingPane; // 0x005C
        float farClippingPane;  // 0x0060
    }; // Size: 0x0090
}
