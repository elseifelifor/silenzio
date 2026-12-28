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

    // Advances the camera by the input and re-renders one frame only when the
    // view/size/tint/skeleton actually changed (or auto-rotate is on). Returns
    // true when the pixel buffer was refreshed.
    bool update(float deltaSeconds, const Input& input);

    // Tightly packed RGBA8, top-down, row-major, width * height * 4 bytes.
    const std::uint8_t* pixels() const;
    std::size_t pixelBytes() const;

    // Loads triangle geometry from a Wavefront OBJ file. Geometry is normalized
    // to the preview height; OBJ materials and texture maps are not loaded.
    bool loadObj(const char* path);
    bool hasExternalModel() const;

    // Loads baked per-paint-kit vertex colors for the currently loaded OBJ model
    // (SKNC color pack produced from real CS2 paint textures + model UVs).
    bool loadSkinPack(const char* path);
    // Applies one baked skin from the loaded pack; paintKit <= 0 restores the
    // model's base (default) colors. Returns false if the skin is unavailable.
    bool setSkinPaintKit(int paintKit);

    // Procedural colored 3D models (no external assets): weapon/knife/gloves/
    // zeus shapes tinted by the selected skin's base/accent colors.
    bool loadProceduralWeapon(const char* kind, const float base[3], const float accent[3],
                              int pattern = 0);
    // Colored character model for a team/agent palette.
    bool loadProceduralAgent(int team, const float suit[3], const float accent[3],
                             const float skin[3], int agentVariant = 0);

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

    friend class Stage;
};

// ---------------------------------------------------------------------------
// Stage: controllable 3D diorama actor for the feature studio (Studio/).
//
// Same CPU rasterizer as CharacterPreview, but with an explicit orbit camera,
// world-space anchors and procedural animation. World units are metres:
// X right, Y up, Z depth; the actor stands on y = 0 facing +Z at the origin.
// Scenes draw solid geometry through the rasterizer and project any world
// point into stage pixels to paint overlays (rings, arcs, hitboxes) on top.
// ---------------------------------------------------------------------------

// World-space point in stage coordinates.
struct StagePoint {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

// Result of Stage::project: pixel position in the same space as width()/height()
// (origin top-left) plus view depth. visible is true only when the point is in
// front of the camera and inside the stage rectangle.
struct ProjectedPoint {
    float x = 0.0f;
    float y = 0.0f;
    float depth = 0.0f;
    bool  visible = false;
};

// Procedural mannequin animation. Idle/Step take time in seconds (t = 0 is the
// start of the cycle), Throw takes progress 0..1 (wind-up, release, follow-through).
enum class StagePose {
    Idle = 0,
    Step,
    Throw
};

// Rig anchor indices returned by Stage::anchor() (same order as the rig):
//  0 pelvis, 1 spine, 2 chest, 3 neck, 4 head,
//  5 shoulderL, 6 elbowL, 7 handL, 8 shoulderR, 9 elbowR, 10 handR,
//  11 hipL, 12 kneeL, 13 footL, 14 hipR, 15 kneeR, 16 footR.
class Stage {
public:
    Stage();
    ~Stage();

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    // Output resolution in pixels (also used by project()).
    void resize(int width, int height);
    int width() const;
    int height() const;

    // Loads the actor. loadObj normalizes any OBJ to 1.72 m tall on y = 0 and
    // provides no rig anchors. loadMannequin builds the procedural humanoid for
    // team 1 (CT) or 2 (T) and fills the anchors.
    bool loadObj(const char* path);
    bool loadMannequin(int team);
    bool hasModel() const;

    // Explicit orbit camera: the camera looks at (tx, ty, tz) from `distance`
    // metres away; yaw/pitch are radians. Default: yaw 0.55, pitch 0.14,
    // distance 5.2, target (0, 0.9, 0).
    void setCamera(float yaw, float pitch, float distance, float tx, float ty, float tz);
    void orbit(float deltaYaw, float deltaPitch);
    void zoomBy(float factor); // multiplies distance, clamped to 2..12 m
    float camYaw() const;
    float camPitch() const;
    float camDistance() const;
    void cameraTarget(float& tx, float& ty, float& tz) const;

    // Actor pose. For the procedural mannequin (loadMannequin) the rig itself
    // is re-posed; for an OBJ actor the whole model moves rigidly (bob/sway for
    // Step, wind-up/snap/follow-through for Throw) and the anchors follow it.
    // The next render() picks it up.
    void setPose(StagePose pose, float t);

    // Re-renders only when camera, size, pose, actor, tint or skeleton changed.
    // Returns true when the pixel buffer was refreshed.
    bool render();

    // Tightly packed RGBA8, top-down, row-major, width * height * 4 bytes.
    const std::uint8_t* pixels() const;

    // Project a world point into stage pixels. Safe before the first render.
    bool project(float wx, float wy, float wz, ProjectedPoint& out) const;
    bool project(const StagePoint& p, ProjectedPoint& out) const;

    // Pixel bounding box of the actor's projected vertices (last render, or
    // current camera if not rendered yet).
    ScreenBounds bounds() const;

    // World-space rig anchors (valid for both mannequin and OBJ actors). Count
    // is 17; every index docs above is always available once a model is loaded.
    // For an OBJ actor the anchors follow the canonical humanoid rig and the
    // rigid-body Step/Throw pose motion.
    int anchorCount() const;
    bool anchor(int index, StagePoint& out) const;

    void setMeshTint(float r, float g, float b);
    void getMeshTint(float& r, float& g, float& b) const;
    void setSkeletonVisible(bool visible);
    bool skeletonVisible() const;
    void setShowGrid(bool show);

private:
    struct Impl;
    Impl* m_impl;
};

} // namespace p3d
