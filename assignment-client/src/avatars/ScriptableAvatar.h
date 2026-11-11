//
//  ScriptableAvatar.h
//  assignment-client/src/avatars
//
//  Created by Clement on 7/22/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_ScriptableAvatar_h
#define hifi_ScriptableAvatar_h

#include <mutex>

#include <atomic>

#include <QThreadPool>

#include <AnimationCache.h>
#include <AnimSkeleton.h>
#include <shared/HifiTypes.h>
#include <AvatarData.h>
#include <ScriptEngine.h>
#include <EntityItem.h>

/**jsdoc
 * The <code>Avatar</code> API is used to manipulate scriptable avatars on the domain. This API is a subset of the 
 * {@link MyAvatar} API. To enable this API, set {@link Agent|Agent.isAvatar} to <code>true</code>.
 *
 * <p>For Interface, client entity, and avatar scripts, see {@link MyAvatar}.</p>
 *
 * @namespace Avatar
 *
 * @hifi-assignment-client
 *
 * @comment IMPORTANT: This group of properties is copied from AvatarData.h; they should NOT be edited here.
 * @property {Vec3} position - The position of the avatar.
 * @property {number} scale=1.0 - The scale of the avatar. The value can be set to anything between <code>0.005</code> and 
 *     <code>1000.0</code>. When the scale value is fetched, it may temporarily be further limited by the domain's settings.
 * @property {number} density - The density of the avatar in kg/m<sup>3</sup>. The density is used to work out its mass in
 *     the application of physics. <em>Read-only.</em>
 * @property {Vec3} handPosition - A user-defined hand position, in world coordinates. The position moves with the avatar
 *    but is otherwise not used or changed by Interface.
 * @property {number} bodyYaw - The left or right rotation about an axis running from the head to the feet of the avatar.
 *     Yaw is sometimes called "heading".
 * @property {number} bodyPitch - The rotation about an axis running from shoulder to shoulder of the avatar. Pitch is
 *     sometimes called "elevation".
 * @property {number} bodyRoll - The rotation about an axis running from the chest to the back of the avatar. Roll is
 *     sometimes called "bank".
 * @property {Quat} orientation - The orientation of the avatar.
 * @property {Quat} headOrientation - The orientation of the avatar's head.
 * @property {number} headPitch - The rotation about an axis running from ear to ear of the avatar's head. Pitch is
 *     sometimes called "elevation".
 * @property {number} headYaw - The rotation left or right about an axis running from the base to the crown of the avatar's
 *     head. Yaw is sometimes called "heading".
 * @property {number} headRoll - The rotation about an axis running from the nose to the back of the avatar's head. Roll is
 *     sometimes called "bank".
 * @property {Vec3} velocity - The current velocity of the avatar.
 * @property {Vec3} angularVelocity - The current angular velocity of the avatar.
 * @property {number} audioLoudness - The instantaneous loudness of the audio input that the avatar is injecting into the
 *     domain.
 * @property {number} audioAverageLoudness - The rolling average loudness of the audio input that the avatar is injecting
 *     into the domain.
 * @property {string} displayName - The avatar's display name.
 * @property {string} sessionDisplayName - <code>displayName's</code> sanitized and default version defined by the avatar mixer 
 *     rather than Interface clients. The result is unique among all avatars present in the domain at the time.
 * @property {boolean} lookAtSnappingEnabled=true - <code>true</code> if the avatar's eyes snap to look at another avatar's
 *     eyes when the other avatar is in the line of sight and also has <code>lookAtSnappingEnabled == true</code>.
 * @property {string} gazeStyle="calm" - How the avatar's eyes behave, for everyone to see: <code>"calm"</code>,
 *     <code>"excited"</code>, <code>"shy"</code>, <code>"sleepy"</code> or <code>"intent"</code>. A style sets how often
 *     and how far the eyes dart, where they rest and how much they meet other people's eyes, what the head does with
 *     them, and how the lids blink.
 * @property {string} skeletonModelURL - The avatar's FST file.
 * @property {AttachmentData[]} attachmentData - Information on the avatar's attachments. 
 *     <p class="important">Deprecated: This property is deprecated and will be removed. Use avatar entities instead.</p>
 * @property {string[]} jointNames - The list of joints in the current avatar model. <em>Read-only.</em>
 * @property {Uuid} sessionUUID - Unique ID of the avatar in the domain. <em>Read-only.</em>
 * @property {Mat4} sensorToWorldMatrix - The scale, rotation, and translation transform from the user's real world to the
 *     avatar's size, orientation, and position in the virtual world. <em>Read-only.</em>
 * @property {Mat4} controllerLeftHandMatrix - The rotation and translation of the left hand controller relative to the
 *     avatar. <em>Read-only.</em>
 * @property {Mat4} controllerRightHandMatrix - The rotation and translation of the right hand controller relative to the
 *     avatar. <em>Read-only.</em>
 * @property {number} sensorToWorldScale - The scale that transforms dimensions in the user's real world to the avatar's
 *     size in the virtual world. <em>Read-only.</em>
 * @property {boolean} hasPriority - <code>true</code> if the avatar is in a "hero" zone, <code>false</code> if it isn't.
 *     <em>Read-only.</em>
 * @property {boolean} hasScriptedBlendshapes=false - <code>true</code> if blend shapes are controlled by scripted actions, 
 *     otherwise <code>false</code>. Set this to <code>true</code> before using the {@link MyAvatar.setBlendshape} method, 
 *     and set back to <code>false</code> after you no longer want scripted control over the blend shapes.
 *     <p><strong>Note:</strong> This property will automatically be set to true if the Controller system has valid facial 
 *     blend shape actions.</p>
 * @property {boolean} hasProceduralBlinkFaceMovement=true - <code>true</code> if avatars blink automatically by animating 
 *     facial blend shapes, <code>false</code> if automatic blinking is disabled. Set this property to <code>false</code> if 
 *     you wish to fully control the blink facial blend shapes via the {@link MyAvatar.setBlendshape} method.
 * @property {boolean} hasProceduralEyeFaceMovement=true - <code>true</code> if the facial blend shapes for an avatar's eyes 
 *     adjust automatically as the eyes move, <code>false</code> if this automatic movement is disabled. Set this property 
 *     to <code>true</code> to prevent the iris from being obscured by the upper or lower lids. Set this property to  
 *     <code>false</code> if you wish to fully control the eye blend shapes via the {@link MyAvatar.setBlendshape} method.
 * @property {boolean} hasAudioEnabledFaceMovement=true - <code>true</code> if the avatar's mouth blend shapes animate 
 *     automatically based on detected microphone input, <code>false</code> if this automatic movement is disabled. Set 
 *     this property to <code>false</code> if you wish to fully control the mouth facial blend shapes via the 
 *     {@link MyAvatar.setBlendshape} method.
 *
 * @example <caption>Create a scriptable avatar.</caption>
 * (function () {
 *     Agent.setIsAvatar(true);
 *     print("Position: " + JSON.stringify(Avatar.position));  // 0, 0, 0
 * }());
 */

class ScriptableAvatar : public AvatarData, public Dependency {
    Q_OBJECT
    Q_PROPERTY(float animationFadeSeconds READ getAnimationFadeSeconds WRITE setAnimationFadeSeconds)

    using Clock = std::chrono::system_clock;
    using TimePoint = Clock::time_point;

public:

    ScriptableAvatar();

    /**jsdoc
     * Starts playing an animation on the avatar.
     * @function Avatar.startAnimation
     * @param {string} url - The animation file's URL. Animation files need to be in glTF or FBX format but only need to 
     *     contain the avatar skeleton and animation data. glTF models may be in JSON or binary format (".gltf" or ".glb" URLs 
     *     respectively).
     *     <p><strong>Warning:</strong> glTF animations currently do not always animate correctly.</p>
     * @param {number} [fps=30] - The frames per second (FPS) rate for the animation playback. 30 FPS is normal speed.
     * @param {number} [priority=1] - <em>Not used.</em>
     * @param {boolean} [loop=false] - <code>true</code> if the animation should loop, <code>false</code> if it shouldn't.
     * @param {boolean} [hold=false] - <em>Not used.</em>
     * @param {number} [firstFrame=0] - The frame at which the animation starts.
     * @param {number} [lastFrame=3.403e+38] - The frame at which the animation stops.
     * @param {string[]} [maskedJoints=[]] - The names of joints that should not be animated.
     */
    /// Allows scripts to run animations.
    Q_INVOKABLE void startAnimation(const QString& url, float fps = 30.0f, float priority = 1.0f, bool loop = false,
                                    bool hold = false, float firstFrame = 0.0f, float lastFrame = FLT_MAX, 
                                    const QStringList& maskedJoints = QStringList());

    /**jsdoc
     * Stops playing the current animation.
     * @function Avatar.stopAnimation
     */
    Q_INVOKABLE void stopAnimation();

    /**jsdoc
     * The crossfade between animations: when an animation starts while another plays, the old one keeps playing and the
     * pose eases from it to the new one over this many seconds (0 switches at once). Default 0.5.
     * @property {number} animationFadeSeconds
     */
    float getAnimationFadeSeconds() const { return _animationFadeSeconds; }
    void setAnimationFadeSeconds(float seconds) { _animationFadeSeconds = glm::clamp(seconds, 0.0f, 5.0f); }

    /**jsdoc
     * Turns the avatar's head toward a point, as far as a head turns (70 degrees left or right, 40 up or down, from
     * where the body faces), easing there; the neck takes part of the turn, the body keeps its facing, and the eyes look
     * at the point. Once this method is called, the script has control of the head for two seconds: call it again to
     * keep it, or every frame to follow something that moves. Then the head eases back to looking ahead.
     * <p>With no animation playing, the turn starts from the pose the avatar has; a joint the script sets while the
     * head turns (with {@link Avatar.setJointRotation}) is overridden until the head is back.</p>
     * @function Avatar.setHeadLookAt
     * @param {Vec3} lookAtTarget - The target point in world coordinates.
     */
    Q_INVOKABLE void setHeadLookAt(const glm::vec3& lookAtTarget);

    /**jsdoc
     * Gets the point the head was last told to look at.
     * @function Avatar.getHeadLookAt
     * @returns {Vec3} The head's look-at target in world coordinates.
     */
    Q_INVOKABLE glm::vec3 getHeadLookAt() const;

    /**jsdoc
     * Gives the head back: it eases back to looking ahead.
     * @function Avatar.releaseHeadLookAtControl
     */
    Q_INVOKABLE void releaseHeadLookAtControl();

    /**jsdoc
     * Makes the avatar's eyes look at a point, for everyone to see, without turning the head. Once this method is
     * called, the script has control of the eyes for two seconds: call it again to keep it. Then the eyes look where
     * the head looks. Other scripts read where an avatar looks in its <code>lookAtPosition</code>.
     * @function Avatar.setEyesLookAt
     * @param {Vec3} lookAtTarget - The target point in world coordinates.
     */
    Q_INVOKABLE void setEyesLookAt(const glm::vec3& lookAtTarget);

    /**jsdoc
     * Gets the point the eyes were last told to look at.
     * @function Avatar.getEyesLookAt
     * @returns {Vec3} The eyes' look-at target in world coordinates.
     */
    Q_INVOKABLE glm::vec3 getEyesLookAt() const;

    /**jsdoc
     * Gives the eyes back: they look where the head looks.
     * @function Avatar.releaseEyesLookAtControl
     */
    Q_INVOKABLE void releaseEyesLookAtControl();

    /**jsdoc
     * Gets the details of the current avatar animation that is being or was recently played.
     * @function Avatar.getAnimationDetails
     * @returns {Avatar.AnimationDetails} The current or recent avatar animation.
     * @example <caption>Report the current animation details.</caption>
     * var animationDetails = Avatar.getAnimationDetails();
     * print("Animation details: " + JSON.stringify(animationDetails));
     */
    Q_INVOKABLE AnimationDetails getAnimationDetails();

    /**jsdoc
     * @comment Uses the base class's JSDoc.
     */
    Q_INVOKABLE virtual QStringList getJointNames() const override;

    /**jsdoc
     * @comment Uses the base class's JSDoc.
     */
    /// Returns the index of the joint with the specified name, or -1 if not found/unknown.
    Q_INVOKABLE virtual int getJointIndex(const QString& name) const override;

    // the getters by name take _jointDataLock once: AvatarData's hold it for reading while the index getter takes it
    // again, and a read inside a read hangs when update(), on another thread, asks to write in between
    using AvatarData::getJointRotation;
    using AvatarData::getJointTranslation;
    using AvatarData::isJointDataValid;
    virtual glm::quat getJointRotation(const QString& name) const override;
    virtual glm::vec3 getJointTranslation(const QString& name) const override;
    virtual bool isJointDataValid(const QString& name) const override;

    /**jsdoc
     * @comment Uses the base class's JSDoc.
     */
    Q_INVOKABLE virtual void setSkeletonModelURL(const QUrl& skeletonModelURL) override;

    // The name and the session name, like the avatar's address above, are set on this object's thread, as everything
    // in its identity packet is; a caller on another thread waits. These are the properties' writers, not new script
    // functions.
    virtual void setDisplayName(const QString& displayName) override;
    virtual void setSessionDisplayName(const QString& sessionDisplayName) override;

    /**jsdoc
     * Sets one of the worn avatar's menu parameters (the .fst's <code>avatarMenu</code>), as a person's Avatar menu does
     * with <code>MyAvatar.setAvatarParameter</code>: everyone sees the avatar with it. Only parameters the avatar shares
     * (<code>"synced": true</code>) are kept; the value is cut to the parameter's type. A value set before the avatar's
     * .fst has arrived is kept until it arrives; changing to another avatar clears them.
     * @function Avatar.setAvatarParameter
     * @param {string} name - The parameter's name, e.g. <code>"Hair"</code>.
     * @param {number} value - The value.
     * @returns {boolean} <code>false</code> if the worn avatar has no such shared parameter, <code>true</code> otherwise.
     */
    Q_INVOKABLE bool setAvatarParameter(const QString& name, float value);

    /**jsdoc
     * Gets one of the worn avatar's shared menu parameters.
     * @function Avatar.getAvatarParameter
     * @param {string} name - The parameter's name.
     * @returns {number} Its value: the one set, else the avatar's default, else <code>0</code>.
     */
    Q_INVOKABLE float getAvatarParameter(const QString& name) const;

    /**jsdoc
     * @comment Uses the base class's JSDoc.
     */
    int sendAvatarDataPacket(bool sendAll = false) override;

    virtual QByteArray toByteArrayStateful(AvatarDataDetail dataDetail, bool dropFaceTracking = false) override;

    /**jsdoc
     * Gets details of all avatar entities.
     * <p><strong>Warning:</strong> Potentially an expensive call. Do not use if possible.</p>
     * @function Avatar.getAvatarEntityData
     * @returns {AvatarEntityMap} Details of all avatar entities.
     * @example <caption>Report the current avatar entities.</caption>
     * var avatarEntityData = Avatar.getAvatarEntityData();
     * print("Avatar entities: " + JSON.stringify(avatarEntityData));
     */
    Q_INVOKABLE AvatarEntityMap getAvatarEntityData() const override;

    AvatarEntityMap getAvatarEntityDataNonDefault() const override;

    AvatarEntityMap getAvatarEntityDataInternal(bool allProperties) const;

    /**jsdoc
     * Sets all avatar entities from an object.
     * <p><strong>Warning:</strong> Potentially an expensive call. Do not use if possible.</p>
     * @function Avatar.setAvatarEntityData
     * @param {AvatarEntityMap} avatarEntityData - Details of the avatar entities.
     */
    Q_INVOKABLE void setAvatarEntityData(const AvatarEntityMap& avatarEntityData) override;

    /**jsdoc
     * @comment Uses the base class's JSDoc.
     */
    Q_INVOKABLE void updateAvatarEntity(const QUuid& entityID, const QByteArray& entityData) override;

    // An agent stopping waits here before it takes down what a skeleton read uses (the model readers, ResourceManager)
    void waitForSkeletonLoads() { _skeletonPool.waitForDone(); }

public slots:
    /**jsdoc
     * @function Avatar.update
     * @param {number} deltaTime - Delta time.
     * @deprecated This function is deprecated and will be removed.
     */
    void update(float deltatime);

    /**jsdoc
     * @function Avatar.setJointMappingsFromNetworkReply
     * @deprecated This function is deprecated and will be removed.
     */
    void setJointMappingsFromNetworkReply();

private:
    AnimationPointer _animation;
    AnimationDetails _animationDetails;
    QStringList _maskedJoints;
    // The skeleton, read and baked as a person's client reads the avatar (ModelCache: the serializer and the baker both
    // given the .fst's mapping), so the .fst's joint names, rotation offsets and "retarget = humanoid" apply to bodies
    // too (2026-11-09: a Lightling body crumpled when only the bare model was read). The read runs on a worker thread
    // and hands the baked model over through this shared slot, which update() takes on the avatar's thread.
    struct SkeletonLoad {
        std::atomic<bool> done { false };
        hfm::Model::Pointer model;  // set before done; null when the read failed
    };
    std::shared_ptr<SkeletonLoad> _skeletonLoad;
    QThreadPool _skeletonPool;  // its own, one thread: a stopping agent can wait for a read still running
                                // (waitForSkeletonLoads), and quick model changes queue instead of baking side by side
    std::shared_ptr<AnimSkeleton> _animSkeleton;
    QUrl _requestedModelURL;  // the skeleton URL without its query, as last set: a query-only change keeps the skeleton
    void startSkeletonLoad(const QUrl& modelURL, const hifi::VariantMultiHash& mapping, const QUrl& mappingBase);
    // The worn avatar's shared menu parameters (from its .fst's avatarMenu) and the values set for them, sent with the
    // AvatarMenuParameters trait as a person's client sends them (MyAvatar::sendAvatarMenuParameters). Under
    // _fstJointLock.
    struct MenuParameter {
        QString type;
        float value { 0.0f };
    };
    QMap<QString, MenuParameter> _menuParameters;
    QHash<QString, float> _menuValuesSet;  // what the script set, kept until the .fst says which parameters exist
    bool _menuRead { false };              // the worn .fst has been read
    void readAvatarMenu(const hifi::VariantMultiHash& mapping);
    QByteArray takeAvatarParameters();                          // under _fstJointLock
    void publishAvatarParameters(const QByteArray& parameters);  // outside it
    QUrl _fstRequestURL;  // the latest .fst asked for; the avatar's thread only
    // the joint names have their own lock, not _jointDataLock: AvatarData's by-name joint calls hold _jointDataLock
    // while they call getJointIndex, and taking it again there hung the script (a set by name). Taken after
    // _jointDataLock, never before it.
    mutable QReadWriteLock _fstJointLock;
    QHash<QString, int> _fstJointIndices; ///< 1-based, since zero is returned for missing keys
    QStringList _fstJointNames; ///< in order of depth-first traversal
    QUrl _skeletonFBXURL;
    QHash<QString, std::vector<AnimPoseVec>> _retargeted;  // animation URL -> its frames on this skeleton (AnimClip's retargeting)
    bool samplePoses(const AnimationPointer& animation, AnimationDetails& details, float deltaTime, AnimPoseVec& poses,
                     bool& ended);
    // the crossfade (2026-10-10, Caitlyn: "a 500ms or 1s blend between them"): the clip being faded from keeps playing,
    // or, when a clip changes again mid-fade, the pose at that moment is faded from
    float _animationFadeSeconds { 0.5f };
    bool _fading { false };
    float _fadeElapsed { 0.0f };
    AnimationPointer _fadeFromAnimation;
    AnimationDetails _fadeFromDetails;
    AnimPoseVec _fadeFromPoses;
    AnimPoseVec _lastPoses;
    std::map<QUuid, EntityItemPointer> _entities;

    // look-at, MyAvatar's calls: a script's target holds for two seconds after each call (set on the script's thread,
    // read in update)
    struct LookAt {
        bool headControlled { false };
        bool eyesControlled { false };
        glm::vec3 headTarget;
        glm::vec3 eyesTarget;
    };
    LookAt advanceLookAt(float deltaTime);
    void applyLookAt(AnimPoseVec& absPoses, const LookAt& lookAt, float deltaTime);
    void aimEyes(const LookAt& lookAt, const glm::vec3& headPosition);
    bool headTurned() const;
    AnimPoseVec posesFromJointData() const;
    bool _wroteJoints { false };    // whether the last update wrote the joints (else they are as a script left them)
    static constexpr float LOOK_AT_CONTROL_SECONDS { 2.0f };
    mutable std::mutex _lookAtMutex;
    glm::vec3 _headLookAtTarget;
    glm::vec3 _eyesLookAtTarget;
    float _headLookAtAge { LOOK_AT_CONTROL_SECONDS };  // seconds since the last setHeadLookAt
    float _eyesLookAtAge { LOOK_AT_CONTROL_SECONDS };
    glm::quat _headTurn;             // the turn the head has now (rig frame), eased toward the target's
    glm::vec3 _lastLookAtPosition;
    std::vector<int> _neckJoints;    // the neck and every joint under it
    std::vector<int> _headJoints;    // the head and every joint under it
    bool _loggedHeadHeight { false };
    glm::vec3 _headAboveHips { 0.0f, 0.6f, 0.0f };  // rig frame, at scale 1: measured once there is a skeleton

    /// Loads the joint indices, names from the FST file (if any)
    void updateJointMappings();

    quint64 _lastSendAvatarDataTime { 0 };

    TimePoint _nextTraitsSendWindow;
};

#endif // hifi_ScriptableAvatar_h
