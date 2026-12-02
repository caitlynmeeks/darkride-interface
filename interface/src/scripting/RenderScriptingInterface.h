//
//  Created by Sam Gondelman on 5/16/19
//  Copyright 2013-2019 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_RenderScriptingInterface_h
#define hifi_RenderScriptingInterface_h

#include <QtCore/QObject>
#include "Application.h"

#include "RenderForward.h"
#include "ViewFrustum.h"
#include <render/ViewResetNotice.h>

/**jsdoc
 * The <code>Render</code> API enables you to configure the graphics engine.
 *
 * @namespace Render
 *
 * @hifi-interface
 * @hifi-client-entity
 * @hifi-avatar
 *
 * @property {Render.RenderMethod} renderMethod - The render method being used.
 * @property {boolean} shadowsEnabled - <code>true</code> if shadows are enabled, <code>false</code> if they're disabled.
 * @property {boolean} ambientOcclusionEnabled - <code>true</code> if ambient occlusion is enabled, <code>false</code> if it's disabled.
 * @property {Render.AntialiasingMethod} antialiasingMethod - The anti-aliasing method being used.
 * @property {number} msaaSamples - The forward render method's multisampling: 1 (none), 2, 4 or 8 samples a pixel.
 * @property {number} viewportResolutionScale - The view port resolution scale, <code>0.1</code> to <code>2.0</code>.
 *     A value outside that range is ignored.
 * @property {boolean} nametagsEnabled - <code>true</code> if nametags are enabled, <code>false</code> if they're disabled.
 * @property {boolean} nametagsShowSelf - <code>true</code> if your nametag should appear above you, <code>false</code> if not.
 * @property {number} maximumTextureMemory - The maximum texture memory in MB.
 * @property {number} farClip - The far clip distance.
 * @property {number} nearClip - The desktop camera's near clip distance, metres (0.08 by default; the HMD keeps 0.08
 *     for the hands). A longer one gives the depth buffer precision in proportion: at 0.3 m, Unity's default, surfaces
 *     a fraction of a millimetre apart stop fighting almost four times farther away; anything nearer than it is cut.
 */
class RenderScriptingInterface : public QObject {
    Q_OBJECT
    Q_PROPERTY(RenderMethod renderMethod READ getRenderMethod WRITE setRenderMethod NOTIFY settingsChanged)
    Q_PROPERTY(bool shadowsEnabled READ getShadowsEnabled WRITE setShadowsEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool vsyncEnabled READ getVsyncEnabled WRITE setVsyncEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool ambientOcclusionEnabled READ getAmbientOcclusionEnabled WRITE setAmbientOcclusionEnabled NOTIFY settingsChanged)
    Q_PROPERTY(AntialiasingMethod antialiasingMethod READ getAntialiasingMethod WRITE setAntialiasingMethod NOTIFY settingsChanged)
    Q_PROPERTY(int msaaSamples READ getMsaaSamples WRITE setMsaaSamples NOTIFY settingsChanged)
    Q_PROPERTY(float viewportResolutionScale READ getViewportResolutionScale WRITE setViewportResolutionScale NOTIFY settingsChanged)
    Q_PROPERTY(bool nametagsEnabled READ getNametagsEnabled WRITE setNametagsEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool nametagsShowSelf READ getNametagsShowSelf WRITE setNametagsShowSelf NOTIFY settingsChanged)
    Q_PROPERTY(int maximumTextureMemory READ getMaximumTextureMemory WRITE setMaximumTextureMemory NOTIFY settingsChanged)
    Q_PROPERTY(float fieldOfView READ getFieldOfView WRITE setFieldOfView NOTIFY settingsChanged)
    Q_PROPERTY(float farClip READ getFarClip WRITE setFarClip NOTIFY settingsChanged)
    Q_PROPERTY(float nearClip READ getNearClip WRITE setNearClip NOTIFY settingsChanged)

public:
    RenderScriptingInterface();

    static RenderScriptingInterface* getInstance();

    /**jsdoc
     * <p>The rendering method is specified by the following values:</p>
     * <table>
     *   <thead>
     *     <tr>
     *       <th>Value</th>
     *       <th>Name</th>
     *       <th>Description</th>
     *   </thead>
     *   <tbody>
     *     <tr>
     *       <td><code>0</code></td>
     *       <td>DEFERRED</td>
     *       <td>More complex rendering pipeline where lighting is applied to the scene as a whole after all objects have been rendered.</td>
     *     </tr>
     *     <tr>
     *       <td><code>1</code></td>
     *       <td>FORWARD</td>
     *       <td>Simpler rendering pipeline where each object in the scene, in turn, is rendered and has lighting applied.</td>
     *     </tr>
     *   </tbody>
     * </table>
     * @typedef {number} Render.RenderMethod
     */
    // RenderMethod enum type
    enum class RenderMethod
    {
        DEFERRED = render::Args::RenderMethod::DEFERRED,
        FORWARD = render::Args::RenderMethod::FORWARD,
    };
    Q_ENUM(RenderMethod)
    static bool isValidRenderMethod(RenderMethod value) {
        return (value >= RenderMethod::DEFERRED && value <= RenderMethod::FORWARD);
    }

    /**jsdoc
     * <p>The anti-aliasing method is specified by the following values:</p>
     * <table>
     *   <thead>
     *     <tr>
     *       <th>Value</th>
     *       <th>Name</th>
     *       <th>Description</th>
     *   </thead>
     *   <tbody>
     *     <tr>
     *       <td><code>0</code></td>
     *       <td>NONE</td>
     *       <td></td>
     *     </tr>
     *     <tr>
     *       <td><code>1</code></td>
     *       <td>TAA</td>
     *       <td></td>
     *     </tr>
     *     <tr>
     *       <td><code>2</code></td>
     *       <td>FXAA</td>
     *       <td></td>
     *     </tr>
     *   </tbody>
     * </table>
     * @typedef {number} Render.AntialiasingMethod
     */
    // AntialiasingMethod enum type
    enum AntialiasingMethod
    {
        NONE,
        TAA,
        FXAA
    };
    Q_ENUM(AntialiasingMethod)
    static bool isValidAntialiasingMethod(AntialiasingMethod value) {
        return (value >= AntialiasingMethod::NONE && value <= AntialiasingMethod::FXAA);
    }

    // Load Settings
    // Synchronize the runtime value to the actual setting
    // Need to be called on start up to re-initialize the runtime to the saved setting states
    void loadSettings();

    // The text of the one banner a visitor gets when the load put a stored field of view or draw distance back to
    // the standard value (render/ViewResetNotice.h), or an empty string. Given once: the call clears it, so a
    // second call gives an empty string. Not a slot: scripts cannot call it.
    QString takeViewResetBannerText();

public slots:
    /**jsdoc
     * Gets the configuration for a rendering job by name.
     * <p><strong>Warning:</strong> For internal, debugging purposes. Subject to change.</p>
     * @function Render.getConfig
     * @param {string} name - The name of the rendering job.
     * @returns {object} The configuration for the rendering job.
     */
    QObject* getConfig(const QString& name) { return qApp->getRenderEngine()->getConfiguration()->getConfig(name); }

    /**jsdoc
     * Gets the render method being used.
     * @function Render.getRenderMethod
     * @returns {Render.RenderMethod} The render method being used.
     * @example <caption>Report the current render method.</caption>
     * var renderMethod = Render.getRenderMethod();
     * print("Current render method: " + Render.getRenderMethodNames()[renderMethod]);
     */
    RenderMethod getRenderMethod() const;

    /**jsdoc
     * Sets the render method to use.
     * @function Render.setRenderMethod
     * @param {Render.RenderMethod} renderMethod - The render method to use.
     */
    void setRenderMethod(RenderMethod renderMethod);

    /**jsdoc
     * Gets the names of the possible render methods, per {@link Render.RenderMethod}.
     * @function Render.getRenderMethodNames
     * @returns {string[]} The names of the possible render methods.
     * @example <caption>Report the names of the possible render methods.</caption>
     * var renderMethods = Render.getRenderMethodNames();
     * print("Render methods:");
     * for (var i = 0; i < renderMethods.length; i++) {
     *     print("- " + renderMethods[i]);
     * }
     */
    QStringList getRenderMethodNames() const;

    /**jsdoc
     * Gets whether or not shadows are enabled.
     * @function Render.getShadowsEnabled
     * @returns {boolean} <code>true</code> if shadows are enabled, <code>false</code> if they're disabled.
     */
    bool getShadowsEnabled() const;

    /**jsdoc
     * Sets whether or not shadows are enabled.
     * @function Render.setShadowsEnabled
     * @param {boolean} enabled - <code>true</code> to enable shadows, <code>false</code> to disable.
     */
    void setShadowsEnabled(bool enabled);

    /**jsdoc
     * Gets whether vsync is on: the swap waits for the display's refresh. Off, the default, the frames are paced at the
     * display's rate and the compositor shows the newest at each refresh, which is even; on macOS the GL swap's wait is
     * two refreshes with the odd frame queued without a wait, so vsync there is uneven.
     * @function Render.getVsyncEnabled
     * @returns {boolean} <code>true</code> if vsync is on, <code>false</code> if off.
     */
    bool getVsyncEnabled() const;

    /**jsdoc
     * Sets whether vsync is on. Default off. <code>TIVOLI_VSYNC</code> in the environment overrides it.
     * @function Render.setVsyncEnabled
     * @param {boolean} enabled - <code>true</code> for vsync, <code>false</code> for paced presents without a wait.
     */
    void setVsyncEnabled(bool enabled);

    /**jsdoc
     * Gets whether or not ambient occlusion is enabled.
     * @function Render.getAmbientOcclusionEnabled
     * @returns {boolean} <code>true</code> if ambient occlusion is enabled, <code>false</code> if it's disabled.
     */
    bool getAmbientOcclusionEnabled() const;

    /**jsdoc
     * Sets whether or not ambient occlusion is enabled.
     * @function Render.setAmbientOcclusionEnabled
     * @param {boolean} enabled - <code>true</code> to enable ambient occlusion, <code>false</code> to disable.
     */
    void setAmbientOcclusionEnabled(bool enabled);

    /**jsdoc
     * Gets the anti-aliasing method being used.
     * @function Render.getAntialiasingMethod
     * @returns {Render.AntialiasingMethod} The anti-aliasing method being used.
     * @example <caption>Report the current anti-aliasing method.</caption>
     * var antialiasingMethod = Render.getAntialiasingMethod();
     * print("Current render method: " + Render.getAntialiasingMethodNames()[antialiasingMethod]);
     */
    AntialiasingMethod getAntialiasingMethod() const;

    /**jsdoc
     * Sets the anti-aliasing method to use.
     * @function Render.setAntialiasingMethod
     * @param {Render.AntialiasingMethod} antialiasingMethod - The anti-aliasing method to use.
     */
    void setAntialiasingMethod(AntialiasingMethod antialiasingMethod);

    /**jsdoc
     * Gets the names of the possible anti-aliasing methods, per {@link Render.AntialiasingMethod}.
     * @function Render.getAntialiasingMethodNames
     * @returns {string[]} The names of the possible anti-aliasing methods.
     * @example <caption>Report the names of the possible anti-aliasing methods.</caption>
     * var antialiasingMethods = Render.getAntialiasingMethodNames();
     * print("Anti-aliasing methods:");
     * for (var i = 0; i < antialiasingMethods.length; i++) {
     *     print("- " + antialiasingMethods[i]);
     * }
     */
    QStringList getAntialiasingMethodNames() const;

    /**jsdoc
     * Gets the forward render method's multisampling: how many samples a pixel its frame is drawn with.
     * @function Render.getMsaaSamples
     * @returns {number} 1 (no multisampling), 2, 4 or 8.
     */
    int getMsaaSamples() const;

    /**jsdoc
     * Sets the forward render method's multisampling. The graphics presets set it too: Potato 1, Low 2, Medium and
     * High 4. Deferred rendering is unaffected.
     * @function Render.setMsaaSamples
     * @param {number} samples - 1 (no multisampling), 2, 4 or 8; anything else rounds down to one of them.
     */
    void setMsaaSamples(int samples);

    /**jsdoc
     * Gets the view port resolution scale.
     * @function Render.getViewportResolutionScale
     * @returns {number} The view port resolution scale, <code>&gt; 0.0</code>.
     */
    float getViewportResolutionScale() const;

    /**jsdoc
     * Sets the view port resolution scale.
     * @function Render.setViewportResolutionScale
     * @param {number} resolutionScale - The view port resolution scale to set, <code>&gt; 0.0</code>.
     */
    void setViewportResolutionScale(float resolutionScale);

    /**jsdoc
     * Gets whether nametags are enabled.
     * @function Render.getNametagsEnabled
     * @returns {boolean} <code>true</code> if nametags are enabled, <code>false</code> if they're disabled.
     */
    bool getNametagsEnabled() const;

    /**jsdoc
     * Sets whether nametags are enabled.
     * @function Render.setNametagsEnabled
     * @param {boolean} enabled - <code>true</code> if nametags are enabled, <code>false</code> if they're disabled.
     */
    void setNametagsEnabled(bool enabled);

    /**jsdoc
     * Gets whether your nametag should appear above you.
     * @function Render.getNametagsShowSelf
     * @returns {boolean} <code>true</code> if your nametag should appear above you, <code>false</code> if not.
     */
    bool getNametagsShowSelf() const;

    /**jsdoc
     * Sets whether your nametag should appear above you.
     * @function Render.setNametagsShowSelf
     * @param {boolean} enabled - <code>true</code> if your nametag should appear above you, <code>false</code> if not.
     */
    void setNametagsShowSelf(bool enabled);

    /**jsdoc
     * Gets the maxmium texture memory in MB.
     * @function Render.getMaximumTextureMemory
     * @returns {number}
     */
    int getMaximumTextureMemory() const;

    /**jsdoc
     * Sets the maxmium texture memory in MB.
     * @function Render.setMaximumTextureMemory
     * @param {number} maximumTextureMemory
     */
    void setMaximumTextureMemory(int maximumTextureMemory);

    /**jsdoc
     * Gets the field of view in degrees.
     * @function Render.getFieldOfView
     * @returns {number}
     */
    float getFieldOfView() const;

    /**jsdoc
     * Sets the field of view in degrees.
     * @function Render.setFieldOfView
     * @param {number} fieldOfView
     */
    void setFieldOfView(float fieldOfView);

    /**jsdoc
     * Gets the far clip distance.
     * @function Render.getFarClip
     * @returns {number}
     */
    float getFarClip() const;

    /**jsdoc
     * Sets the far clip distance.
     * @function Render.setFarClip
     * @param {number} farClip
     */
    void setFarClip(float farClip);

    /**jsdoc
     * Gets the desktop camera's near clip distance.
     * @function Render.getNearClip
     * @returns {number} metres
     */
    float getNearClip() const;

    /**jsdoc
     * Sets the desktop camera's near clip distance, 0.01 to 5 m, until the app is closed: the next start begins from
     * the default again. The depth buffer's precision grows in proportion.
     * @function Render.setNearClip
     * @param {number} nearClip - metres
     */
    void setNearClip(float nearClip);

signals:

    /**jsdoc
     * Triggered when one of the <code>Render</code> API's properties changes.
     * @function Render.settingsChanged
     * @returns {Signal}
     * @example <caption>Report when a render setting changes.</caption>
     * Render.settingsChanged.connect(function () {
     *     print("Render setting changed");
     * });
     * // Toggle Developer > Render > Shadows or similar to trigger.
     */
    void settingsChanged();

private:
    // One lock to serialize and access safely all the settings
    mutable ReadWriteLockable _renderSettingLock;

    // Runtime value of each settings
    // forward (Forward+) is the default since 2026-10-16: the point and spot lights with their shadows and cookies,
    // the sun's cascades, the terrain, the mirrors, the outline and Bloom all draw on it, in one multisampled pass;
    // deferred stays a choice (Developer > Render > Forward Rendering off, or the setting) for what it alone has:
    // ambient occlusion, temporal antialiasing, subsurface scattering
    int _renderMethod{ render::Args::RenderMethod::FORWARD };
    bool _shadowsEnabled{ true };
    bool _vsyncEnabled{ false };
    bool _ambientOcclusionEnabled{ true };
    int _antialiasingMethod{ AntialiasingMethod::NONE };
    int _msaaSamples{ 4 };
    float _viewportResolutionScale{ 1.0f };
    bool _nametagsEnabled{ true };
    bool _nametagsShowSelf{ false };
    // int _maximumTextureMemory{ 8192 }; // handled by gpu::Texture
    float _fieldOfView{ DEFAULT_FIELD_OF_VIEW_DEGREES };
    float _farClip { DEFAULT_FAR_CLIP };
    float _nearClip { DEFAULT_NEAR_CLIP };
    render::ViewResets _viewResetsAtLoad;

    // Actual settings saved on disk
    Setting::Handle<int> _renderMethodSetting{ "renderMethod", _renderMethod };
    Setting::Handle<bool> _shadowsEnabledSetting{ "shadowsEnabled", _shadowsEnabled };
    // the display plugin reads this key itself when it activates (OpenGLDisplayPlugin::activate)
    Setting::Handle<bool> _vsyncEnabledSetting{ "vsyncEnabled", _vsyncEnabled };
    Setting::Handle<bool> _ambientOcclusionEnabledSetting{ "ambientOcclusionEnabled", _ambientOcclusionEnabled };
    Setting::Handle<int> _antialiasingMethodSetting{ "antialiasingMethod", _antialiasingMethod };
    Setting::Handle<int> _msaaSamplesSetting{ "msaaSamples", _msaaSamples };
    // settings saved before forward became the default keep their method once; this marks the one move to forward
    Setting::Handle<bool> _forwardDefaultAppliedSetting{ "forwardDefaultApplied", false };
    Setting::Handle<float> _viewportResolutionScaleSetting{ "viewportResolutionScale", _viewportResolutionScale };
    Setting::Handle<bool> _nametagsEnabledSetting{ "nametagsEnabled", _nametagsEnabled };
    Setting::Handle<bool> _nametagsShowSelfSetting{ "nametagsShowSelf", _nametagsShowSelf };
    Setting::Handle<int> _maximumTextureMemorySetting{ "maximumTextureMemory", 8192 };
    Setting::Handle<float> _fieldOfViewSetting{ "fieldOfView", _fieldOfView };
    Setting::Handle<float> _farClipSetting{ "farClip", _farClip };
    Setting::Handle<float> _nearClipSetting{ "nearClip", _nearClip };

    // Force assign both setting AND runtime value to the parameter value
    void forceRenderMethod(RenderMethod renderMethod);
    void forceShadowsEnabled(bool enabled);
    void forceVsyncEnabled(bool enabled);
    void forceAmbientOcclusionEnabled(bool enabled);
    void forceMsaaSamples(int samples);
    void forceAntialiasingMethod(AntialiasingMethod antialiasingMethod);
    void forceViewportResolutionScale(float scale);
    void forceNametagsEnabled(bool enabled);
    void forceNametagsShowSelf(bool enabled);
    void forceMaximumTextureMemory(int maximumTextureMemory);
    void forceFieldOfView(float fieldOfView);
    void forceFarClip(float farClip);
    void forceNearClip(float nearClip);

    static std::once_flag registry_flag;
};

#endif  // hifi_RenderScriptingInterface_h
