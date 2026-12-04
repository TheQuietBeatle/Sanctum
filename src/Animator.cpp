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
std::string normalizedName(std::string name) {
    const std::size_t underscore = name.find_last_of('_');
    if (underscore != std::string::npos && underscore + 1 < name.size() &&
        std::all_of(name.begin() + static_cast<std::ptrdiff_t>(underscore) + 1, name.end(),
                    [](unsigned char c) { return std::isdigit(c) != 0; })) {
        name.erase(underscore);
    }
    for (char& c : name) {
        c = (c == '-' || c == '_') ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

} // namespace

void Animator::bind(const Model& model) {
    model_ = &model;
    const std::size_t n = model.nodes.size();
    restGlobal_.assign(n, glm::mat4(1.0F));
    global_.assign(n, glm::mat4(1.0F));
    rotation_.assign(n, glm::quat(1.0F, 0.0F, 0.0F, 0.0F));
    offset_.assign(n, glm::vec3(0.0F));
    for (std::size_t i = 0; i < n; ++i) {
        const ModelNode& node = model.nodes[i];
        restGlobal_[i] = node.parent >= 0 ? restGlobal_[static_cast<std::size_t>(node.parent)] * node.local : node.local;
    }
    bones_.fill(glm::mat4(1.0F));
    update();
}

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

glm::vec3 Animator::restPosition(int node) const { return glm::vec3(restGlobal_[static_cast<std::size_t>(node)][3]); }
glm::vec3 Animator::position(int node) const { return glm::vec3(global_[static_cast<std::size_t>(node)][3]); }

glm::vec3 Animator::posedPoint(int node, glm::vec3 restPoint) const {
    const std::size_t n = static_cast<std::size_t>(node);
    return glm::vec3(global_[n] * glm::inverse(restGlobal_[n]) * glm::vec4(restPoint, 1.0F));
}

glm::quat Animator::rotationAbout(int node, glm::vec3 modelAxis, float degrees) const {
    // The node frame's axes in model space are the columns of its rest global (possibly scaled,
    // possibly mirrored). The model axis in that frame is inverse(frame) * axis.
    const glm::mat3 frame(restGlobal_[static_cast<std::size_t>(node)]);
    const glm::vec3 local = glm::normalize(glm::inverse(frame) * modelAxis);
    const float sign = glm::determinant(frame) < 0.0F ? -1.0F : 1.0F;
    return glm::angleAxis(glm::radians(degrees) * sign, local);
}

void Animator::resetPose() {
    std::fill(rotation_.begin(), rotation_.end(), glm::quat(1.0F, 0.0F, 0.0F, 0.0F));
    std::fill(offset_.begin(), offset_.end(), glm::vec3(0.0F));
}

void Animator::rotate(int node, const glm::quat& local) {
    glm::quat& q = rotation_[static_cast<std::size_t>(node)];
    q = q * local;
}

void Animator::offset(int node, glm::vec3 modelOffset) { offset_[static_cast<std::size_t>(node)] += modelOffset; }

void Animator::update() {
    if (!model_) return;
    const std::vector<ModelNode>& nodes = model_->nodes;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        glm::mat4 local = nodes[i].local * glm::mat4_cast(rotation_[i]);
        glm::mat4 g = nodes[i].parent >= 0 ? global_[static_cast<std::size_t>(nodes[i].parent)] * local : local;
        if (offset_[i] != glm::vec3(0.0F)) {
            g = glm::translate(glm::mat4(1.0F), offset_[i]) * g;
        }
        global_[i] = g;
    }
    const std::vector<ModelBone>& bones = model_->bones;
    for (std::size_t b = 0; b < bones.size() && b < bones_.size(); ++b) {
        bones_[b] = bones[b].node >= 0 ? global_[static_cast<std::size_t>(bones[b].node)] * bones[b].inverseBind
                                       : glm::mat4(1.0F);
    }
}

void PlayerRig::bind(const Model& model) {
    ready_ = false;
    if (!model.skinned) return;
    animator_.bind(model);
    static const char* const names[Count] = {
        "Bip001 Pelvis",    "Bip001 Spine",     "Bip001 L Thigh",   "Bip001 R Thigh",
        "Bip001 L Calf",    "Bip001 R Calf",    "Bip001 L UpperArm", "Bip001 R UpperArm",
        "Bip001 L Forearm", "Bip001 R Forearm", "Bip001 L Foot",    "Bip001 R Foot",
        "Bip001 L Toe0",    "Bip001 R Toe0",    "Bip001 L Hand",    "Bip001 R Hand"};
    bool all = true;
    std::printf("Player rig bones:\n");
    for (int b = 0; b < Count; ++b) {
        node_[static_cast<std::size_t>(b)] = animator_.findNode(names[b]);
        const int n = node_[static_cast<std::size_t>(b)];
        std::printf("  %-18s -> %s\n", names[b], n >= 0 ? animator_.nodeName(n).c_str() : "NOT FOUND");
        all = all && n >= 0;
    }
    if (!all) {
        std::printf("  Player rig incomplete: drawn in the rest pose\n");
        return;
    }
    auto at = [this](Bone b) { return animator_.restPosition(node_[static_cast<std::size_t>(b)]); };

    // Body axes from the rest pose: up is +Y, left runs from the right hip to the left hip,
    // forward = left x up (checked against the toes, which point forward).
    up_ = glm::vec3(0.0F, 1.0F, 0.0F);
    glm::vec3 left = at(LThigh) - at(RThigh);
    left = glm::normalize(left - up_ * glm::dot(left, up_));
    forward_ = glm::normalize(glm::cross(left, up_));
    if (glm::dot(at(LToe) - at(LFoot), forward_) < 0.0F) {
        forward_ = -forward_; // a mirrored rig: keep forward where the toes point
        left = -left;
    }
    lateral_ = left;

    // Each limb turns about the axis perpendicular to its rest direction and the way it should
    // move: rotating a direction d about cross(d, t) turns it towards t.
    auto swing = [&](Bone from, Bone to, glm::vec3 towards) {
        return glm::normalize(glm::cross(glm::normalize(at(to) - at(from)), towards));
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
    restFootY_ = std::min({at(LFoot).y, at(RFoot).y, at(LToe).y, at(RToe).y});
    // The heel's underside is below the ankle joint (the Foot bone), about 2 cm behind it.
    restHeel_[0] = at(LFoot) - forward_ * 0.02F;
    restHeel_[1] = at(RFoot) - forward_ * 0.02F;
    restHeel_[0].y = restHeel_[1].y = restFootY_;
    std::printf("  forward (%.2f %.2f %.2f), left (%.2f %.2f %.2f); thigh axis L (%.2f %.2f %.2f) R (%.2f %.2f %.2f)\n",
                forward_.x, forward_.y, forward_.z, left.x, left.y, left.z, swingAxis_[LThigh].x,
                swingAxis_[LThigh].y, swingAxis_[LThigh].z, swingAxis_[RThigh].x, swingAxis_[RThigh].y,
                swingAxis_[RThigh].z);
    ready_ = true;
}

void PlayerRig::pose(float walk, float phase, float time) {
    if (!ready_) return;
    const float w = std::clamp(walk, 0.0F, 1.0F);
    const float idle = 1.0F - w;
    const float s = std::sin(phase);
    auto turn = [this](Bone b, glm::vec3 axis, float degrees) {
        const int n = node_[static_cast<std::size_t>(b)];
        animator_.rotate(n, animator_.rotationAbout(n, axis, degrees));
    };

    animator_.resetPose();
    // Legs: thighs +-28 degrees, left and right opposite; knees bend only on the back swing.
    turn(LThigh, swingAxis_[LThigh], 28.0F * s * w);
    turn(RThigh, swingAxis_[RThigh], -28.0F * s * w);
    turn(LCalf, swingAxis_[LCalf], std::max(0.0F, -std::sin(phase + 0.6F)) * 40.0F * w);
    turn(RCalf, swingAxis_[RCalf], std::max(0.0F, std::sin(phase + 0.6F)) * 40.0F * w);

    // Arms: 10 degrees closer to the body than the A-pose, swinging +-18 degrees against the
    // same-side leg; elbows bent 15 degrees, more as the arm comes forward.
    const float leftArm = -s * w;
    const float rightArm = s * w;
    turn(LUpperArm, armDownAxis_[0], 10.0F);
    turn(RUpperArm, armDownAxis_[1], 10.0F);
    turn(LUpperArm, swingAxis_[LUpperArm], 18.0F * leftArm);
    turn(RUpperArm, swingAxis_[RUpperArm], 18.0F * rightArm);
    turn(LForearm, swingAxis_[LForearm], 15.0F + 8.0F * leftArm);
    turn(RForearm, swingAxis_[RForearm], 15.0F + 8.0F * rightArm);

    // Hips turn with the forward leg (+-4 degrees); the spine turns back twice as far, so the
    // shoulders end up +-4 degrees the other way. Turning about up by a positive angle moves
    // the left hip backwards, hence the minus.
    turn(Pelvis, up_, -4.0F * s * w);
    turn(Spine, up_, 8.0F * s * w);
    // Breathing while standing: spine pitch +-1.5 degrees at 0.25 Hz.
    turn(Spine, lateral_, 1.5F * std::sin(glm::two_pi<float>() * 0.25F * time) * idle);

    animator_.update();
    // Keep the lowest heel or toe on the floor: the hips drop as the legs spread and rise as
    // they pass, which is the walk bounce, twice per stride (2 * phase), up to about 7 cm.
    const auto y = [this](Bone b) { return animator_.position(node_[static_cast<std::size_t>(b)]).y; };
    const float leftHeel = animator_.posedPoint(node_[LFoot], restHeel_[0]).y;
    const float rightHeel = animator_.posedPoint(node_[RFoot], restHeel_[1]).y;
    const float lowest = std::min({leftHeel, rightHeel, y(LToe), y(RToe)});
    animator_.offset(node_[Pelvis], up_ * (restFootY_ - lowest));
    animator_.update();
}

} // namespace sanctum
