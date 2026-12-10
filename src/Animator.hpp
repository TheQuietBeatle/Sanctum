// Animator.hpp
// Skeletal (bone) animation for the GPU-skinned models: Animator poses any skinned Model, and
// PlayerRig uses it for Doctor Strange's procedural walk and idle breathing. The resulting bone
// matrices are uploaded to the skinned vertex shader in NavigationDemoGL.cpp. See Animator.cpp.
//
#pragma once

#include "Model.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <string>
#include <vector>

namespace sanctum {

// Poses a GPU-skinned Model: per-node local rotation overrides (applied after the node's
// rest transform) and model-space translation offsets, then the final bone matrices
// (node global * inverse bind) for the skinned shader. All storage is allocated in bind().
class Animator {
public:
    void bind(const Model& model);
    [[nodiscard]] bool bound() const { return model_ != nullptr; }

    // Finds a node by biped name, e.g. "Bip001 L Thigh". Exporters write "Bip001-L-Thigh_0129"
    // or "Bip001_L_Thigh": spaces, '-' and '_' are treated alike, case is ignored and a trailing
    // "_<digits>" is dropped. Returns -1 if there is none.
    [[nodiscard]] int findNode(const std::string& bipedName) const;
    // The node's original name in the model file (for log messages).
    [[nodiscard]] const std::string& nodeName(int node) const;

    // Rest-pose model-space position and linear part of a node.
    [[nodiscard]] glm::vec3 restPosition(int node) const;
    // Posed model-space position of a node (after update()).
    [[nodiscard]] glm::vec3 position(int node) const;
    // Where a model-space rest-pose point attached to `node` is now (after update()).
    [[nodiscard]] glm::vec3 posedPoint(int node, glm::vec3 restPoint) const;

    // Rotation of `degrees` about `modelAxis`, expressed in the node's own frame at rest: the
    // bone turns about that model-space axis (through its joint) whatever its rest orientation.
    [[nodiscard]] glm::quat rotationAbout(int node, glm::vec3 modelAxis, float degrees) const;

    void resetPose();                              // all overrides back to the rest pose
    void rotate(int node, const glm::quat& local); // multiplies onto the node's override
    void offset(int node, glm::vec3 modelOffset);  // adds a model-space move to the node (and children)

    void update(); // node globals and bone matrices from the overrides
    // Pointer to the bone matrices, ready to upload with glUniformMatrix4fv.
    [[nodiscard]] const glm::mat4* boneMatrices() const { return bones_.data(); }
    [[nodiscard]] int boneCount() const { return static_cast<int>(model_ ? model_->bones.size() : 0); }

private:
    // The model being posed (not owned).
    const Model* model_{};
    // Per node: rest-pose global matrix, posed global matrix, rotation override, model-space move.
    std::vector<glm::mat4> restGlobal_;
    std::vector<glm::mat4> global_;
    std::vector<glm::quat> rotation_;
    std::vector<glm::vec3> offset_;
    std::array<glm::mat4, maxSkinBones> bones_{};
};

// The player's procedural walk and idle on a 3ds Max Biped (Bip001) skeleton.
class PlayerRig {
public:
    // Binds the animator and finds the biped bones; prints what it found.
    void bind(const Model& model);
    [[nodiscard]] bool ready() const { return ready_; }

    // walk: 0 standing .. 1 full walking speed (smoothed by the caller); phase: walk cycle
    // angle (radians); time: seconds, for breathing. Uploadable matrices are in animator().
    void pose(float walk, float phase, float time);
    [[nodiscard]] const Animator& animator() const { return animator_; }

private:
    // The bones the walk uses (L = left, R = right); node_ holds each one's node index.
    enum Bone { Pelvis, Spine, LThigh, RThigh, LCalf, RCalf, LUpperArm, RUpperArm, LForearm, RForearm,
                LFoot, RFoot, LToe, RToe, LHand, RHand, Count };
    Animator animator_;
    std::array<int, Count> node_{};
    // Rotation axes in model space, worked out from the rest pose in bind().
    glm::vec3 up_{0.0F, 1.0F, 0.0F};
    glm::vec3 forward_{1.0F, 0.0F, 0.0F};
    glm::vec3 lateral_{0.0F, 0.0F, 1.0F};
    std::array<glm::vec3, Count> swingAxis_{}; // limb: positive = towards forward (knees: backward)
    glm::vec3 armDownAxis_[2]{};               // upper arms: positive = towards the body
    float restFootY_{};
    glm::vec3 restHeel_[2]{}; // floor contact under each ankle (moves with the foot)
    bool ready_{false};
};

} // namespace sanctum
