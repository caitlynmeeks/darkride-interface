//
//  WornItemNumbers.h
//  interface/src/avatar
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WornItemNumbers_h
#define hifi_WornItemNumbers_h

#include <vector>

#include <EntityItemProperties.h>
#include <EntityItemPropertiesMacros.h>

// One property of an entity that holds a float (a float, a vector, a rotation, a cube or a list of them, property
// groups included), with the test the entity server's edit decoder makes of it: isFiniteEditValue, or for the particle
// effect's "not set" values isFiniteOrUnsetEditValue (NaN taken, an infinity refused).
struct WornItemNumberField {
    EntityPropertyList property;
    const char* name;
    bool (*finite)(const EntityItemProperties&);
};

// Every float-holding property, made from the property definitions (EntityItemProperties.h and the group headers).
// tests/worn-items-pass R12 fails if an entity reader or the edit decoder carries a float-holding property this list
// lacks. A property that doesn't apply to an item's type holds its default, which is finite (or "not set").
inline const std::vector<WornItemNumberField>& wornItemNumberFields() {
    using P = EntityItemProperties;
#define FIELD(PROPERTY, TEST, GETTER) { PROPERTY, #PROPERTY, [](const P& p) { return TEST(p.GETTER); } }
    static const std::vector<WornItemNumberField> FIELDS {
        FIELD(PROP_POSITION, isFiniteEditValue, getPosition()),
        FIELD(PROP_DIMENSIONS, isFiniteEditValue, getDimensions()),
        FIELD(PROP_ROTATION, isFiniteEditValue, getRotation()),
        FIELD(PROP_REGISTRATION_POINT, isFiniteEditValue, getRegistrationPoint()),
        FIELD(PROP_QUERY_AA_CUBE, isFiniteEditValue, getQueryAACube()),
        FIELD(PROP_TRACK_OFFSET, isFiniteEditValue, getTrackOffset()),
        FIELD(PROP_DENSITY, isFiniteEditValue, getDensity()),
        FIELD(PROP_VELOCITY, isFiniteEditValue, getVelocity()),
        FIELD(PROP_ANGULAR_VELOCITY, isFiniteEditValue, getAngularVelocity()),
        FIELD(PROP_GRAVITY, isFiniteEditValue, getGravity()),
        FIELD(PROP_ACCELERATION, isFiniteEditValue, getAcceleration()),
        FIELD(PROP_DAMPING, isFiniteEditValue, getDamping()),
        FIELD(PROP_ANGULAR_DAMPING, isFiniteEditValue, getAngularDamping()),
        FIELD(PROP_RESTITUTION, isFiniteEditValue, getRestitution()),
        FIELD(PROP_FRICTION, isFiniteEditValue, getFriction()),
        FIELD(PROP_LIFETIME, isFiniteEditValue, getLifetime()),
        FIELD(PROP_CLONE_LIFETIME, isFiniteEditValue, getCloneLifetime()),
        FIELD(PROP_CLONE_LIMIT, isFiniteEditValue, getCloneLimit()),
        FIELD(PROP_LOCAL_POSITION, isFiniteEditValue, getLocalPosition()),
        FIELD(PROP_LOCAL_ROTATION, isFiniteEditValue, getLocalRotation()),
        FIELD(PROP_LOCAL_VELOCITY, isFiniteEditValue, getLocalVelocity()),
        FIELD(PROP_LOCAL_ANGULAR_VELOCITY, isFiniteEditValue, getLocalAngularVelocity()),
        FIELD(PROP_LOCAL_DIMENSIONS, isFiniteEditValue, getLocalDimensions()),
        FIELD(PROP_ALPHA, isFiniteEditValue, getAlpha()),
        FIELD(PROP_LIFESPAN, isFiniteEditValue, getLifespan()),
        FIELD(PROP_EMIT_RATE, isFiniteEditValue, getEmitRate()),
        FIELD(PROP_EMIT_SPEED, isFiniteEditValue, getEmitSpeed()),
        FIELD(PROP_SPEED_SPREAD, isFiniteEditValue, getSpeedSpread()),
        FIELD(PROP_EMIT_ORIENTATION, isFiniteEditValue, getEmitOrientation()),
        FIELD(PROP_EMIT_DIMENSIONS, isFiniteEditValue, getEmitDimensions()),
        FIELD(PROP_EMIT_RADIUS_START, isFiniteEditValue, getEmitRadiusStart()),
        FIELD(PROP_POLAR_START, isFiniteEditValue, getPolarStart()),
        FIELD(PROP_POLAR_FINISH, isFiniteEditValue, getPolarFinish()),
        FIELD(PROP_AZIMUTH_START, isFiniteEditValue, getAzimuthStart()),
        FIELD(PROP_AZIMUTH_FINISH, isFiniteEditValue, getAzimuthFinish()),
        FIELD(PROP_EMIT_ACCELERATION, isFiniteEditValue, getEmitAcceleration()),
        FIELD(PROP_ACCELERATION_SPREAD, isFiniteEditValue, getAccelerationSpread()),
        FIELD(PROP_PARTICLE_RADIUS, isFiniteEditValue, getParticleRadius()),
        FIELD(PROP_RADIUS_SPREAD, isFiniteEditValue, getRadiusSpread()),
        FIELD(PROP_RADIUS_START, isFiniteOrUnsetEditValue, getRadiusStart()),
        FIELD(PROP_RADIUS_FINISH, isFiniteOrUnsetEditValue, getRadiusFinish()),
        FIELD(PROP_COLOR_START, isFiniteOrUnsetEditValue, getColorStart()),
        FIELD(PROP_COLOR_FINISH, isFiniteOrUnsetEditValue, getColorFinish()),
        FIELD(PROP_ALPHA_SPREAD, isFiniteEditValue, getAlphaSpread()),
        FIELD(PROP_ALPHA_START, isFiniteOrUnsetEditValue, getAlphaStart()),
        FIELD(PROP_ALPHA_FINISH, isFiniteOrUnsetEditValue, getAlphaFinish()),
        FIELD(PROP_PARTICLE_SPIN, isFiniteEditValue, getParticleSpin()),
        FIELD(PROP_SPIN_SPREAD, isFiniteEditValue, getSpinSpread()),
        FIELD(PROP_SPIN_START, isFiniteOrUnsetEditValue, getSpinStart()),
        FIELD(PROP_SPIN_FINISH, isFiniteOrUnsetEditValue, getSpinFinish()),
        FIELD(PROP_MODEL_SCALE, isFiniteEditValue, getModelScale()),
        FIELD(PROP_JOINT_ROTATIONS, isFiniteEditValue, getJointRotations()),
        FIELD(PROP_JOINT_TRANSLATIONS, isFiniteEditValue, getJointTranslations()),
        FIELD(PROP_INTENSITY, isFiniteEditValue, getIntensity()),
        FIELD(PROP_EXPONENT, isFiniteEditValue, getExponent()),
        FIELD(PROP_CUTOFF, isFiniteEditValue, getCutoff()),
        FIELD(PROP_FALLOFF_RADIUS, isFiniteEditValue, getFalloffRadius()),
        FIELD(PROP_LINE_HEIGHT, isFiniteEditValue, getLineHeight()),
        FIELD(PROP_TEXT_ALPHA, isFiniteEditValue, getTextAlpha()),
        FIELD(PROP_BACKGROUND_ALPHA, isFiniteEditValue, getBackgroundAlpha()),
        FIELD(PROP_LEFT_MARGIN, isFiniteEditValue, getLeftMargin()),
        FIELD(PROP_RIGHT_MARGIN, isFiniteEditValue, getRightMargin()),
        FIELD(PROP_TOP_MARGIN, isFiniteEditValue, getTopMargin()),
        FIELD(PROP_BOTTOM_MARGIN, isFiniteEditValue, getBottomMargin()),
        FIELD(PROP_TEXT_EFFECT_THICKNESS, isFiniteEditValue, getTextEffectThickness()),
        FIELD(PROP_TRACK_POINTS, isFiniteEditValue, getTrackPoints()),
        FIELD(PROP_TRACK_BANK, isFiniteEditValue, getTrackBank()),
        FIELD(PROP_TRACK_DWELL, isFiniteEditValue, getTrackDwell()),
        FIELD(PROP_TRACK_SPEED, isFiniteEditValue, getTrackSpeed()),
        FIELD(PROP_TRACK_ACCELERATION, isFiniteEditValue, getTrackAcceleration()),
        FIELD(PROP_TRAIN_DISTANCE, isFiniteEditValue, getTrainDistance()),
        FIELD(PROP_TRAIN_SPEED, isFiniteEditValue, getTrainSpeed()),
        FIELD(PROP_TRAIN_DWELL, isFiniteEditValue, getTrainDwell()),
        FIELD(PROP_TRACK_WIDTH, isFiniteEditValue, getTrackWidth()),
        FIELD(PROP_TRACK_HEIGHT, isFiniteEditValue, getTrackHeight()),
        FIELD(PROP_TRACK_CLEARANCE, isFiniteEditValue, getTrackClearance()),
        FIELD(PROP_TRACK_PYLON_SPACING, isFiniteEditValue, getTrackPylonSpacing()),
        FIELD(PROP_TRACK_PYLON_FLOOR, isFiniteEditValue, getTrackPylonFloor()),
        FIELD(PROP_LINE_POINTS, isFiniteEditValue, getLinePoints()),
        FIELD(PROP_STROKE_WIDTHS, isFiniteEditValue, getStrokeWidths()),
        FIELD(PROP_STROKE_NORMALS, isFiniteEditValue, getNormals()),
        FIELD(PROP_STROKE_COLORS, isFiniteEditValue, getStrokeColors()),
        FIELD(PROP_MATERIAL_MAPPING_POS, isFiniteEditValue, getMaterialMappingPos()),
        FIELD(PROP_MATERIAL_MAPPING_SCALE, isFiniteEditValue, getMaterialMappingScale()),
        FIELD(PROP_MATERIAL_MAPPING_ROT, isFiniteEditValue, getMaterialMappingRot()),
        FIELD(PROP_MINOR_GRID_EVERY, isFiniteEditValue, getMinorGridEvery()),
        FIELD(PROP_TERRAIN_VOXEL_SIZE, isFiniteEditValue, getVoxelSize()),
        FIELD(PROP_GRAB_LEFT_EQUIPPABLE_POSITION_OFFSET, isFiniteEditValue, getGrab().getEquippableLeftPosition()),
        FIELD(PROP_GRAB_LEFT_EQUIPPABLE_ROTATION_OFFSET, isFiniteEditValue, getGrab().getEquippableLeftRotation()),
        FIELD(PROP_GRAB_RIGHT_EQUIPPABLE_POSITION_OFFSET, isFiniteEditValue, getGrab().getEquippableRightPosition()),
        FIELD(PROP_GRAB_RIGHT_EQUIPPABLE_ROTATION_OFFSET, isFiniteEditValue, getGrab().getEquippableRightRotation()),
        FIELD(PROP_GRAB_EQUIPPABLE_INDICATOR_SCALE, isFiniteEditValue, getGrab().getEquippableIndicatorScale()),
        FIELD(PROP_GRAB_EQUIPPABLE_INDICATOR_OFFSET, isFiniteEditValue, getGrab().getEquippableIndicatorOffset()),
        FIELD(PROP_VEHICLE_MASS, isFiniteEditValue, getVehicle().getMass()),
        FIELD(PROP_VEHICLE_CENTER_OF_MASS, isFiniteEditValue, getVehicle().getCenterOfMass()),
        FIELD(PROP_VEHICLE_MAX_STEER_ANGLE, isFiniteEditValue, getVehicle().getMaxSteerAngle()),
        FIELD(PROP_VEHICLE_MAX_TORQUE, isFiniteEditValue, getVehicle().getMaxTorque()),
        FIELD(PROP_VEHICLE_MIN_RPM, isFiniteEditValue, getVehicle().getMinRPM()),
        FIELD(PROP_VEHICLE_MAX_RPM, isFiniteEditValue, getVehicle().getMaxRPM()),
        FIELD(PROP_VEHICLE_REVERSE_GEAR_RATIO, isFiniteEditValue, getVehicle().getReverseGearRatio()),
        FIELD(PROP_VEHICLE_FINAL_DRIVE_RATIO, isFiniteEditValue, getVehicle().getFinalDriveRatio()),
        FIELD(PROP_VEHICLE_MAX_BRAKE_TORQUE, isFiniteEditValue, getVehicle().getMaxBrakeTorque()),
        FIELD(PROP_VEHICLE_MAX_HAND_BRAKE_TORQUE, isFiniteEditValue, getVehicle().getMaxHandBrakeTorque()),
        FIELD(PROP_VEHICLE_SUSPENSION_FREQUENCY, isFiniteEditValue, getVehicle().getSuspensionFrequency()),
        FIELD(PROP_VEHICLE_SUSPENSION_DAMPING, isFiniteEditValue, getVehicle().getSuspensionDamping()),
        FIELD(PROP_VEHICLE_THROTTLE, isFiniteEditValue, getVehicle().getThrottle()),
        FIELD(PROP_VEHICLE_STEERING, isFiniteEditValue, getVehicle().getSteering()),
        FIELD(PROP_VEHICLE_BRAKE, isFiniteEditValue, getVehicle().getBrake()),
        FIELD(PROP_VEHICLE_HAND_BRAKE, isFiniteEditValue, getVehicle().getHandBrake()),
        FIELD(PROP_VEHICLE_ENGINE_RPM, isFiniteEditValue, getVehicle().getEngineRPM()),
        FIELD(PROP_VEHICLE_ENVELOPE_VOLUME, isFiniteEditValue, getVehicle().getEnvelopeVolume()),
        FIELD(PROP_VEHICLE_CENTER_OF_BUOYANCY, isFiniteEditValue, getVehicle().getCenterOfBuoyancy()),
        FIELD(PROP_VEHICLE_GAS_DENSITY, isFiniteEditValue, getVehicle().getGasDensity()),
        FIELD(PROP_VEHICLE_MAX_THRUST, isFiniteEditValue, getVehicle().getMaxThrust()),
        FIELD(PROP_VEHICLE_MAX_VERTICAL_THRUST, isFiniteEditValue, getVehicle().getMaxVerticalThrust()),
        FIELD(PROP_VEHICLE_THRUST_POINT, isFiniteEditValue, getVehicle().getThrustPoint()),
        FIELD(PROP_VEHICLE_DRAG_AREA, isFiniteEditValue, getVehicle().getDragArea()),
        FIELD(PROP_VEHICLE_ANGULAR_DRAG_AREA, isFiniteEditValue, getVehicle().getAngularDragArea()),
        FIELD(PROP_VEHICLE_RUDDER_AREA, isFiniteEditValue, getVehicle().getRudderArea()),
        FIELD(PROP_VEHICLE_ELEVATOR_AREA, isFiniteEditValue, getVehicle().getElevatorArea()),
        FIELD(PROP_VEHICLE_FIN_POINT, isFiniteEditValue, getVehicle().getFinPoint()),
        FIELD(PROP_VEHICLE_MAX_FIN_ANGLE, isFiniteEditValue, getVehicle().getMaxFinAngle()),
        FIELD(PROP_VEHICLE_BALLAST_RATE, isFiniteEditValue, getVehicle().getBallastRate()),
        FIELD(PROP_VEHICLE_VENT_RATE, isFiniteEditValue, getVehicle().getVentRate()),
        FIELD(PROP_VEHICLE_PITCH, isFiniteEditValue, getVehicle().getPitch()),
        FIELD(PROP_VEHICLE_LIFT, isFiniteEditValue, getVehicle().getLift()),
        FIELD(PROP_VEHICLE_TRIM, isFiniteEditValue, getVehicle().getTrim()),
        FIELD(PROP_VEHICLE_BALLAST, isFiniteEditValue, getVehicle().getBallast()),
        FIELD(PROP_VEHICLE_FILL, isFiniteEditValue, getVehicle().getFill()),
        FIELD(PROP_VEHICLE_WING_AREA, isFiniteEditValue, getVehicle().getWingArea()),
        FIELD(PROP_VEHICLE_WING_SPAN, isFiniteEditValue, getVehicle().getWingSpan()),
        FIELD(PROP_VEHICLE_WING_POINT, isFiniteEditValue, getVehicle().getWingPoint()),
        FIELD(PROP_VEHICLE_TILT, isFiniteEditValue, getVehicle().getTilt()),
        FIELD(PROP_PULSE_MIN, isFiniteEditValue, getPulse().getMin()),
        FIELD(PROP_PULSE_MAX, isFiniteEditValue, getPulse().getMax()),
        FIELD(PROP_PULSE_PERIOD, isFiniteEditValue, getPulse().getPeriod()),
        FIELD(PROP_ANIMATION_FPS, isFiniteEditValue, getAnimation().getFPS()),
        FIELD(PROP_ANIMATION_FRAME_INDEX, isFiniteEditValue, getAnimation().getCurrentFrame()),
        FIELD(PROP_ANIMATION_FIRST_FRAME, isFiniteEditValue, getAnimation().getFirstFrame()),
        FIELD(PROP_ANIMATION_LAST_FRAME, isFiniteEditValue, getAnimation().getLastFrame()),
        FIELD(PROP_KEYLIGHT_INTENSITY, isFiniteEditValue, getKeyLight().getIntensity()),
        FIELD(PROP_KEYLIGHT_DIRECTION, isFiniteEditValue, getKeyLight().getDirection()),
        FIELD(PROP_KEYLIGHT_SHADOW_BIAS, isFiniteEditValue, getKeyLight().getShadowBias()),
        FIELD(PROP_KEYLIGHT_SHADOW_MAX_DISTANCE, isFiniteEditValue, getKeyLight().getShadowMaxDistance()),
        FIELD(PROP_AMBIENT_LIGHT_INTENSITY, isFiniteEditValue, getAmbientLight().getAmbientIntensity()),
        FIELD(PROP_HAZE_RANGE, isFiniteEditValue, getHaze().getHazeRange()),
        FIELD(PROP_HAZE_GLARE_ANGLE, isFiniteEditValue, getHaze().getHazeGlareAngle()),
        FIELD(PROP_HAZE_CEILING, isFiniteEditValue, getHaze().getHazeCeiling()),
        FIELD(PROP_HAZE_BASE_REF, isFiniteEditValue, getHaze().getHazeBaseRef()),
        FIELD(PROP_HAZE_BACKGROUND_BLEND, isFiniteEditValue, getHaze().getHazeBackgroundBlend()),
        FIELD(PROP_HAZE_KEYLIGHT_RANGE, isFiniteEditValue, getHaze().getHazeKeyLightRange()),
        FIELD(PROP_HAZE_KEYLIGHT_ALTITUDE, isFiniteEditValue, getHaze().getHazeKeyLightAltitude()),
        FIELD(PROP_BLOOM_INTENSITY, isFiniteEditValue, getBloom().getBloomIntensity()),
        FIELD(PROP_BLOOM_THRESHOLD, isFiniteEditValue, getBloom().getBloomThreshold()),
        FIELD(PROP_BLOOM_SIZE, isFiniteEditValue, getBloom().getBloomSize()),
        FIELD(PROP_TONE_MAPPING_EXPOSURE, isFiniteEditValue, getToneMapping().getExposure()),
        FIELD(PROP_START_ANGLE, isFiniteEditValue, getRing().getStartAngle()),
        FIELD(PROP_END_ANGLE, isFiniteEditValue, getRing().getEndAngle()),
        FIELD(PROP_INNER_RADIUS, isFiniteEditValue, getRing().getInnerRadius()),
        FIELD(PROP_INNER_START_ALPHA, isFiniteEditValue, getRing().getInnerStartAlpha()),
        FIELD(PROP_INNER_END_ALPHA, isFiniteEditValue, getRing().getInnerEndAlpha()),
        FIELD(PROP_OUTER_START_ALPHA, isFiniteEditValue, getRing().getOuterStartAlpha()),
        FIELD(PROP_OUTER_END_ALPHA, isFiniteEditValue, getRing().getOuterEndAlpha()),
        FIELD(PROP_MAJOR_TICK_MARKS_ANGLE, isFiniteEditValue, getRing().getMajorTickMarksAngle()),
        FIELD(PROP_MINOR_TICK_MARKS_ANGLE, isFiniteEditValue, getRing().getMinorTickMarksAngle()),
        FIELD(PROP_MAJOR_TICK_MARKS_LENGTH, isFiniteEditValue, getRing().getMajorTickMarksLength()),
        FIELD(PROP_MINOR_TICK_MARKS_LENGTH, isFiniteEditValue, getRing().getMinorTickMarksLength()),
    };
#undef FIELD
    return FIELDS;
}

// Whether every number in another avatar's worn item, as this app has read it (EntityItemProperties::constructFromBuffer),
// is finite: the read item's own fields, tested in place (no copy, nothing written or encoded, no shared state).
inline bool wornItemNumbersFinite(const EntityItemProperties& read) {
    for (const auto& field : wornItemNumberFields()) {
        if (!field.finite(read)) {
            return false;
        }
    }
    return true;
}

#endif  // hifi_WornItemNumbers_h
