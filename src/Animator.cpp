// Animator.cpp
// Skeletal animation on the GPU (see Animator.hpp).
//
// Animator poses any skinned Model (one loaded with keepSkin = true): it holds a rotation and a
// move for every node of the skeleton, combines them with the rest pose into each node's
// "global" (model-space) matrix, and produces one bone matrix per bone for the skinned vertex
// shader. PlayerRig uses an Animator to make Doctor Strange walk, swing his arms and breathe,
// all computed in code (procedural animation), not from an animation file.
// NavigationDemoGL.cpp: main() calls playerRig.bind() once and playerRig.pose() every frame;
// DoomRig (in NavigationDemoGL.cpp) uses its own Animator to raise Doom's right arm once at start-up.
//
// Spec, Scenes: a player model that fits the theme (Doctor Strange) navigates the scenes.
#include "Animator.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace sanctum {
namespace {

// "Bip001-L-Thigh_0129" -> "bip001 l thigh".
// Makes bone names from different exporters comparable; used by Animator::findNode().
std::string normalizedName(std::string name) {
    const std::size_t underscore = name.find_last_of('_');
    if (underscore != std::string::npos && underscore + 1 < name.size() &&
        std::all_of(name.begin() + static_cast<std::ptrdiff_t>(underscore) + 1, name.end(),
                    [](unsigned char c) { return std::isdigit(c) != 0; })) {
        // drop the trailing "_<digits>"
        name.erase(underscore);
    }
    for (char& c : name) {
        c = (c == '-' || c == '_') ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

} // namespace

// Attaches the animator to a skinned model and allocates every per-node array once, so the
// per-frame update() never allocates memory. Called once at start-up.
void Animator::bind(const Model& model) {
    model_ = &model;
    const std::size_t nodeCount = model.nodes.size();
    restGlobal_.assign(nodeCount, glm::mat4(1.0F));
    global_.assign(nodeCount, glm::mat4(1.0F));
    rotation_.assign(nodeCount, glm::quat(1.0F, 0.0F, 0.0F, 0.0F));
    offset_.assign(nodeCount, glm::vec3(0.0F));
    for (std::size_t i = 0; i < nodeCount; ++i) {
        const ModelNode& node = model.nodes[i];
        // Rest-pose global = parent's global * own local. Parents come first in `nodes`, so the parent's
        // value is already computed.
        restGlobal_[i] = node.parent >= 0 ? restGlobal_[static_cast<std::size_t>(node.parent)] * node.local : node.local;
    }
    bones_.fill(glm::mat4(1.0F));
    update();
}

// Linear search by normalized name; called by PlayerRig::bind() at start-up only.
int Animator::findNode(const std::string& bipedName) const {
    if (!model_) return -1;
    const std::string wanted = normalizedName(bipedName);
    for (std::size_t i = 0; i < model_->nodes.size(); ++i) {
        if (normalizedName(model_->nodes[i].name) == wanted) return static_cast<int>(i);
    }
    return -1;
}

const std::string& Animator::nodeName(int node) const {
    return model_->nodes[static_cast<std::size_t>(node)].name;
}

// Column 3 of a transform matrix is its translation, i.e. where the joint is.
glm::vec3 Animator::restPosition(int node) const { return glm::vec3(restGlobal_[static_cast<std::size_t>(node)][3]); }
glm::vec3 Animator::position(int node) const { return glm::vec3(global_[static_cast<std::size_t>(node)][3]); }

// inverse(rest) takes the point into the node's own frame; the posed global brings it back to
// model space where the node is now. Used for the heels, which are points on the foot bone.
glm::vec3 Animator::posedPoint(int node, glm::vec3 restPoint) const {
    const std::size_t index = static_cast<std::size_t>(node);
    return glm::vec3(global_[index] * glm::inverse(restGlobal_[index]) * glm::vec4(restPoint, 1.0F));
}

glm::quat Animator::rotationAbout(int node, glm::vec3 modelAxis, float degrees) const {
    // The node frame's axes in model space are the columns of its rest global (possibly scaled,
    // possibly mirrored). The model axis in that frame is inverse(frame) * axis.
    const glm::mat3 frame(restGlobal_[static_cast<std::size_t>(node)]);
    const glm::vec3 local = glm::normalize(glm::inverse(frame) * modelAxis);
    // A mirrored frame turns the other way, so flip the angle to keep the same visible direction.
    const float sign = glm::determinant(frame) < 0.0F ? -1.0F : 1.0F;
    return glm::angleAxis(glm::radians(degrees) * sign, local);
}

// Clears every rotation and move. Called at the start of each PlayerRig::pose() (and by DoomRig)
// before the new rotations are added.
void Animator::resetPose() {
    std::fill(rotation_.begin(), rotation_.end(), glm::quat(1.0F, 0.0F, 0.0F, 0.0F));
    std::fill(offset_.begin(), offset_.end(), glm::vec3(0.0F));
}

// Adds a rotation to a node's override (quaternion product = apply both rotations).
// Called by PlayerRig::pose() and DoomRig.
void Animator::rotate(int node, const glm::quat& local) {
    glm::quat& nodeRotation = rotation_[static_cast<std::size_t>(node)];
    nodeRotation = nodeRotation * local;
}

void Animator::offset(int node, glm::vec3 modelOffset) { offset_[static_cast<std::size_t>(node)] += modelOffset; }

// Recomputes every node's global matrix from the overrides, then the bone matrices the skinned
// shader uploads. Called by PlayerRig::pose() (and DoomRig) after setting the overrides.
void Animator::update() {
    if (!model_) return;
    const std::vector<ModelNode>& nodes = model_->nodes;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        // local = rest transform, then this frame's extra rotation (mat4_cast: quaternion -> matrix)
        glm::mat4 local = nodes[i].local * glm::mat4_cast(rotation_[i]);
        glm::mat4 nodeGlobal = nodes[i].parent >= 0 ? global_[static_cast<std::size_t>(nodes[i].parent)] * local : local;
        if (offset_[i] != glm::vec3(0.0F)) {
            // The move is applied in model space, after everything else; children inherit it because
            // their global starts from this one.
            nodeGlobal = glm::translate(glm::mat4(1.0F), offset_[i]) * nodeGlobal;
        }
        global_[i] = nodeGlobal;
    }
    const std::vector<ModelBone>& bones = model_->bones;
    for (std::size_t boneIndex = 0; boneIndex < bones.size() && boneIndex < bones_.size(); ++boneIndex) {
        // Bone matrix = posed global * inverse bind: takes a vertex from its bind (rest) position to
        // where the bone has moved it. The vertex shader blends up to 4 of these per vertex.
        bones_[boneIndex] = bones[boneIndex].node >= 0 ? global_[static_cast<std::size_t>(bones[boneIndex].node)] * bones[boneIndex].inverseBind
                                       : glm::mat4(1.0F);
    }
}

// Called once by main() with the player model. Finds the 16 biped bones used by the walk, then
// works out the body's up / forward / left directions and each limb's swing axis from the rest
// pose. If any bone is missing, ready() stays false and the player is drawn in the rest pose.
void PlayerRig::bind(const Model& model) {
    ready_ = false;
    if (!model.skinned) return;
    animator_.bind(model);
    static const char* const names[Count] = {
        "Bip001 Pelvis",    "Bip001 Spine",     "Bip001 L Thigh",   "Bip001 R Thigh",
        "Bip001 L Calf",    "Bip001 R Calf",    "Bip001 L UpperArm", "Bip001 R UpperArm",
        "Bip001 L Forearm", "Bip001 R Forearm", "Bip001 L Foot",    "Bip001 R Foot",
        "Bip001 L Toe0",    "Bip001 R Toe0",    "Bip001 L Hand",    "Bip001 R Hand"};
    bool allFound = true;
    std::printf("Player rig bones:\n");
    for (int bone = 0; bone < Count; ++bone) {
        node_[static_cast<std::size_t>(bone)] = animator_.findNode(names[bone]);
        const int nodeIndex = node_[static_cast<std::size_t>(bone)];
        std::printf("  %-18s -> %s\n", names[bone], nodeIndex >= 0 ? animator_.nodeName(nodeIndex).c_str() : "NOT FOUND");
        allFound = allFound && nodeIndex >= 0;
    }
    if (!allFound) {
        std::printf("  Player rig incomplete: drawn in the rest pose\n");
        return;
    }
    auto restPositionOf = [this](Bone bone) { return animator_.restPosition(node_[static_cast<std::size_t>(bone)]); };

    // Body axes from the rest pose: up is +Y, left runs from the right hip to the left hip,
    // forward = left x up (checked against the toes, which point forward).
    up_ = glm::vec3(0.0F, 1.0F, 0.0F);
    glm::vec3 left = restPositionOf(LThigh) - restPositionOf(RThigh);
    left = glm::normalize(left - up_ * glm::dot(left, up_));
    forward_ = glm::normalize(glm::cross(left, up_));
    if (glm::dot(restPositionOf(LToe) - restPositionOf(LFoot), forward_) < 0.0F) {
        forward_ = -forward_; // a mirrored rig: keep forward where the toes point
        left = -left;
    }
    lateral_ = left;

    // Each limb turns about the axis perpendicular to its rest direction and the way it should
    // move: rotating a direction d about cross(d, t) turns it towards t.
    auto swing = [&](Bone from, Bone to, glm::vec3 towards) {
        return glm::normalize(glm::cross(glm::normalize(restPositionOf(to) - restPositionOf(from)), towards));
    };
    swingAxis_[LThigh] = swing(LThigh, LCalf, forward_);
    swingAxis_[RThigh] = swing(RThigh, RCalf, forward_);
    swingAxis_[LCalf] = swing(LCalf, LFoot, -forward_); // knees bend backwards
    swingAxis_[RCalf] = swing(RCalf, RFoot, -forward_);
    swingAxis_[LUpperArm] = swing(LUpperArm, LForearm, forward_);
    swingAxis_[RUpperArm] = swing(RUpperArm, RForearm, forward_);
    swingAxis_[LForearm] = swing(LForearm, LHand, forward_); // elbows bend forwards
    swingAxis_[RForearm] = swing(RForearm, RHand, forward_);
    armDownAxis_[0] = swing(LUpperArm, LForearm, -up_);
    armDownAxis_[1] = swing(RUpperArm, RForearm, -up_);
    restFootY_ = std::min({restPositionOf(LFoot).y, restPositionOf(RFoot).y, restPositionOf(LToe).y, restPositionOf(RToe).y});
    // The heel's underside is below the ankle joint (the Foot bone), about 2 cm behind it.
    restHeel_[0] = restPositionOf(LFoot) - forward_ * 0.02F;
    restHeel_[1] = restPositionOf(RFoot) - forward_ * 0.02F;
    restHeel_[0].y = restHeel_[1].y = restFootY_;
    std::printf("  forward (%.2f %.2f %.2f), left (%.2f %.2f %.2f); thigh axis L (%.2f %.2f %.2f) R (%.2f %.2f %.2f)\n",
                forward_.x, forward_.y, forward_.z, left.x, left.y, left.z, swingAxis_[LThigh].x,
                swingAxis_[LThigh].y, swingAxis_[LThigh].z, swingAxis_[RThigh].x, swingAxis_[RThigh].y,
                swingAxis_[RThigh].z);
    ready_ = true;
}

// Called every frame by main() (after navigation.update()) to pose Doctor Strange.
// walk: 0 standing .. 1 full walking speed; phase: position in the walk cycle (radians; main()
// advances it by 1.6 cycles per second times walk); time: seconds since start (for breathing).
// All motion is a sine wave of `phase`, so it is time-based and smooth at any frame rate.
void PlayerRig::pose(float walk, float phase, float time) {
    if (!ready_) return;
    const float walkAmount = std::clamp(walk, 0.0F, 1.0F);
    // idle is 1 when standing still: breathing fades in as walking fades out
    const float idle = 1.0F - walkAmount;
    const float phaseSine = std::sin(phase);
    auto turn = [this](Bone bone, glm::vec3 axis, float degrees) {
        const int nodeIndex = node_[static_cast<std::size_t>(bone)];
        animator_.rotate(nodeIndex, animator_.rotationAbout(nodeIndex, axis, degrees));
    };

    animator_.resetPose();
    // Legs: thighs +-28 degrees, left and right opposite; knees bend only on the back swing.
    turn(LThigh, swingAxis_[LThigh], 28.0F * phaseSine * walkAmount);
    turn(RThigh, swingAxis_[RThigh], -28.0F * phaseSine * walkAmount);
    turn(LCalf, swingAxis_[LCalf], std::max(0.0F, -std::sin(phase + 0.6F)) * 40.0F * walkAmount);
    turn(RCalf, swingAxis_[RCalf], std::max(0.0F, std::sin(phase + 0.6F)) * 40.0F * walkAmount);

    // Arms: 10 degrees closer to the body than the A-pose, swinging +-18 degrees against the
    // same-side leg; elbows bent 15 degrees, more as the arm comes forward.
    const float leftArm = -phaseSine * walkAmount;
    const float rightArm = phaseSine * walkAmount;
    turn(LUpperArm, armDownAxis_[0], 10.0F);
    turn(RUpperArm, armDownAxis_[1], 10.0F);
    turn(LUpperArm, swingAxis_[LUpperArm], 18.0F * leftArm);
    turn(RUpperArm, swingAxis_[RUpperArm], 18.0F * rightArm);
    turn(LForearm, swingAxis_[LForearm], 15.0F + 8.0F * leftArm);
    turn(RForearm, swingAxis_[RForearm], 15.0F + 8.0F * rightArm);

    // Hips turn with the forward leg (+-4 degrees); the spine turns back twice as far, so the
    // shoulders end up +-4 degrees the other way. Turning about up by a positive angle moves
    // the left hip backwards, hence the minus.
    turn(Pelvis, up_, -4.0F * phaseSine * walkAmount);
    turn(Spine, up_, 8.0F * phaseSine * walkAmount);
    // Breathing while standing: spine pitch +-1.5 degrees at 0.25 Hz.
    turn(Spine, lateral_, 1.5F * std::sin(glm::two_pi<float>() * 0.25F * time) * idle);

    animator_.update();
    // Keep the lowest heel or toe on the floor: the hips drop as the legs spread and rise as
    // they pass, which is the walk bounce, twice per stride (2 * phase), up to about 7 cm.
    const auto boneHeight = [this](Bone bone) { return animator_.position(node_[static_cast<std::size_t>(bone)]).y; };
    const float leftHeel = animator_.posedPoint(node_[LFoot], restHeel_[0]).y;
    const float rightHeel = animator_.posedPoint(node_[RFoot], restHeel_[1]).y;
    const float lowest = std::min({leftHeel, rightHeel, boneHeight(LToe), boneHeight(RToe)});
    animator_.offset(node_[Pelvis], up_ * (restFootY_ - lowest));
    animator_.update();
}

} // namespace sanctum
