#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace p3d {

// Screen-space joint position for the latest rendered frame, in preview pixels
// (origin top-left, same space as width()/height()).
struct ScreenJoint {
    float x = 0.0f;
    float y = 0.0f;
    float depth = 0.0f;
    bool  visible = false;
};

// Bounding rectangle of the model's projected vertices for the latest frame.
struct ScreenBounds {
    bool  valid = false;
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
};

// Input collected by the caller (e.g. from ImGui) for one frame.
struct Input {
    float dragX = 0.0f;  // mouse delta in pixels while dragging
    float dragY = 0.0f;
    float wheel = 0.0f;  // wheel delta
};

// Self-contained 3D character preview widget.
//
// Renders a shaded, skeleton-rigged character into a CPU buffer of RGBA8
// pixels. No Direct3D, no ImGui, no game data: the caller decides how to
// present the pixels. Rotation and zoom are handled internally.
class CharacterPreview {
public:
    CharacterPreview();
    ~CharacterPreview();

    CharacterPreview(const CharacterPreview&) = delete;
    CharacterPreview& operator=(const CharacterPreview&) = delete;

    // Output resolution in pixels. Cheap: only reallocates on change.
    void resize(int width, int height);
    int width() const;
    int height() const;

    // Advances the camera by the input and re-renders one frame.
    void update(float deltaSeconds, const Input& input);

    // Tightly packed RGBA8, top-down, row-major, width * height * 4 bytes.
    const std::uint8_t* pixels() const;
    std::size_t pixelBytes() const;

    // Loads triangle geometry from a Wavefront OBJ file. Geometry is normalized
    // to the preview height; OBJ materials and texture maps are not loaded.
    bool loadObj(const char* path);
    bool hasExternalModel() const;

    void resetView();
    float zoom() const;
    void setZoom(float distance);

    void setSkeletonVisible(bool visible);
    bool skeletonVisible() const;

    // Latest-frame projection data, for overlaying ESP elements/drag markers so
    // they line up with the rendered model. Empty/invalid until the first render.
    const std::vector<ScreenJoint>& projectedJoints() const;
    ScreenBounds projectedBounds() const;

    void setAutoRotate(bool enabled);
    bool autoRotate() const;

    // Multiplies mesh vertex colors at render time (chams preview tint).
    // r,g,b in 0..1; identity = (1,1,1).
    void setMeshTint(float r, float g, float b);
    void getMeshTint(float& r, float& g, float& b) const;

private:
    struct Impl;
    Impl* m_impl;
};

} // namespace p3d
