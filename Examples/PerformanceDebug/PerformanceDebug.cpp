#define eCryModule eCryM_EnginePlugin
#include <CryCore/Platform/platform.h>

// Code Modification - Release Build: CryThreadImpl leaves an assert-only local unused with Release assertions disabled.
#if defined(_RELEASE)
#pragma warning(push)
#pragma warning(disable: 4189)
#endif
#include <Cry3DEngine/I3DEngine.h>
#include <Cry3DEngine/ITimeOfDay.h>
#include <CryInput/IInput.h>
#include <CryInput/IHardwareMouse.h>
#include <CryRenderer/IRenderer.h>
#include <CryRenderer/IRenderAuxGeom.h>
#include <CrySystem/ICryPlugin.h>
#include <CrySystem/IConsole.h>
#include <CrySystem/File/ICryPak.h> // Code Modification - Preset Group Detection: Reads the quality group .cfg files.
#include <CrySystem/ConsoleRegistration.h>
#include <CrySystem/ITimer.h>
#include <CrySystem/Scaleform/IFlashUI.h> // Code Modification - Scaleform Panel
#include <CryCore/Platform/CryWindows.h> // Code Modification - Panel Mouse

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <CryCore/Platform/platform_impl.inl>
#if defined(_RELEASE)
#pragma warning(pop)
#endif
// End of Code Modification - Release Build

// Code Modification - Performance Debug: Keep session settings in the owning system and reflect their live readback.
namespace
{

using Lighting = ITimeOfDay::SLevelIndirectLighting;
using Reflection = ITimeOfDay::EReflectionMethod;
using Diffuse = ITimeOfDay::EDiffuseGIMode;
using Probe = ITimeOfDay::EProbeGIMethod;

enum class Action { Variable, Preset, ReflectionPreset, Scale, FrameCap, DiffuseGI, ReflectionMethod, ProbeMethod, SSR, Depth, CloudShadows, SpecularBounces, Restore,
	// Code Modification - Session GI Selectors: Rows backed by the r_GI session CVars instead of the level settings.
	SessionGI, SessionProbeMethod, SessionReflections,
	// End of Code Modification - Session GI Selectors
	// Code Modification - DLSS Upscaler: Rows that hand AA and input resolution to DLSS and back.
	Upscaler, DLSSQuality, DLSSModel, DLSSInfo,
	// End of Code Modification - DLSS Upscaler
	// Code Modification - DLSS Reflex and Frame Generation: The frame generation selector and the read-only notes that replace
	// rows the runtime cannot honor (no frame generation plugin, Reflex forced on by frame generation).
	FrameGeneration, FrameGenerationNote, ReflexNote,
	// End of Code Modification - DLSS Reflex and Frame Generation
	// Code Modification - GI Debug Rows: A console value picked from named entries whose numbers are not consecutive.
	Choice,
	// End of Code Modification - GI Debug Rows
	Voxel, // Code Modification - Voxel GI Rows
	AOToggle, AOMethod // Code Modification - Ambient Occlusion Rows: RTAO and Screen-space AO switches, screen-space method
};

// Code Modification - GI Debug Rows
struct ChoiceEntry
{
	int value;
	const char* label;
};
// End of Code Modification - GI Debug Rows

// Code Modification - Voxel GI Rows: One SVOGI level value; exactly one of the member pointers is set.
struct VoxelEntry
{
	const char* label;
	float ITimeOfDay::TotalIllumAdv::*number;
	int ITimeOfDay::TotalIllumAdv::*integer;
	bool ITimeOfDay::TotalIllumAdv::*flag;
	float low, high, step;
};
#define PD_NUMBER(label, member, low, high, step) { label, &ITimeOfDay::TotalIllumAdv::member, nullptr, nullptr, low, high, step }
#define PD_INTEGER(label, member, low, high, step) { label, nullptr, &ITimeOfDay::TotalIllumAdv::member, nullptr, low, high, step }
#define PD_FLAG(label, member) { label, nullptr, nullptr, &ITimeOfDay::TotalIllumAdv::member, 0, 1, 1 }
const VoxelEntry voxelEntries[] =
{
	PD_INTEGER("Number of bounces", numberOfBounces, 0, 3, 1),
	PD_NUMBER("Diffuse amplifier", diffuseAmplifier, 0, 10, .1f),
	PD_NUMBER("Saturation", saturation, 0, 4, .05f),
	PD_NUMBER("Propagation booster", propagationBooster, 0, 4, .05f),
	PD_NUMBER("Diffuse cone width", diffuseConeWidth, 1, 36, 1),
	PD_NUMBER("Portals deform", portalsDeform, 0, 1, .05f),
	PD_NUMBER("Portals inject", portalsInject, 0, 10, .1f),
	PD_FLAG("Specular from diffuse", specularFromDiffuse),
	PD_FLAG("Update lighting", updateLighting),
	PD_FLAG("Halfres kernel primary", halfResKernelPrimary),
	PD_FLAG("Halfres kernel secondary", halfresKernelSecondary),
	PD_FLAG("Use light probes", useLightProbes),
	PD_NUMBER("Voxelization LOD ratio", voxelizationLodRatio, .5f, 14, .25f),
	PD_INTEGER("Voxelization map border", voxelizationMapBorder, 0, 512, 8),
	PD_INTEGER("Voxel pool resolution", voxelPoolResolution, 128, 256, 64),
	PD_NUMBER("Objects max view distance", objectsMaxViewDistance, 0, 128, 4),
	PD_INTEGER("Sun RSM inject", sunRSMInject, 0, 16, 1),
	PD_FLAG("Shadows from sun", shadowsFromSun),
	PD_NUMBER("Shadows softness", shadowsSoftness, .2f, 5, .1f),
	PD_FLAG("Shadows from heightmap", shadowsFromHeightmap),
	PD_FLAG("Troposphere", troposphere_Active),
	PD_NUMBER("Troposphere brightness", troposphere_Brightness, 0, 8, .1f),
	PD_NUMBER("Troposphere density", troposphere_Density, 0, 8, .1f),
	PD_FLAG("Analytical occluders", analyticalOccluders),
	PD_FLAG("Analytical GI", analyticalGI),
	PD_FLAG("Trace voxels", traceVoxels),
	PD_FLAG("Stream voxels", streamVoxels),
	PD_NUMBER("Translucent brightness", translucentBrightness, 0, 8, .1f),
	PD_NUMBER("Point lights bias", pointLightsBias, 0, 1, .05f),
	PD_NUMBER("High gloss occlusion", highGlossOcclusion, -100, 1, 1),
};
#undef PD_NUMBER
#undef PD_INTEGER
#undef PD_FLAG
constexpr ChoiceEntry rtaoViews[] = { { 0, "Final AO" }, { 2, "Ray traced only" }, { 6, "Screen space only" } };

ITimeOfDay::TotalIllumAdv& VoxelValues()
{
	return gEnv->p3DEngine->GetTimeOfDay()->GetCurrentPreset().GetConstants().GetTotalIlluminationAdvParams();
}

float ReadVoxel(const VoxelEntry& entry)
{
	const auto& values = VoxelValues();
	return entry.number ? values.*entry.number : entry.integer ? float(values.*entry.integer) : float(values.*entry.flag);
}

void WriteVoxel(const VoxelEntry& entry, float value)
{
	auto& values = VoxelValues();
	if (entry.number)
		values.*entry.number = value;
	else if (entry.integer)
		values.*entry.integer = int(floorf(value + .5f));
	else
		values.*entry.flag = value > .5f;
}
// End of Code Modification - Voxel GI Rows

struct Row
{
	const char* section;
	const char* label;
	Action action;
	const char* cvar = nullptr;
	float low = 0;
	float high = 1;
	float step = 1;
	const char* const* names = nullptr;
	// Code Modification - GI Debug Rows
	const ChoiceEntry* choices = nullptr;
	int choiceCount = 0;
	// End of Code Modification - GI Debug Rows
	const VoxelEntry* voxel = nullptr; // Code Modification - Voxel GI Rows
	// Code Modification - Menu Row Levels: 0 for a top row, 1 for a setting of the row above it, 2 for a setting of a level 1 row.
	// The HUD indents children and draws one guide line per level, so the group of a setting is visible without a prefix in its
	// name; 'parent' marks the switch that owns a group (drawn bold).
	int level = 0;
	bool parent = false;
	// End of Code Modification - Menu Row Levels
};

struct Preset
{
	const char* name;
	int group;
};

// Code Modification - Graphics Presets: The player controls internal resolution separately.
constexpr Preset presets[] = { { "Low", 1 }, { "Medium", 2 }, { "High", 3 }, { "Very High", 4 } };
#include "QualityGroups.h"
constexpr const char* groups[] = { "sys_spec_ObjectDetail", "sys_spec_Shadows", "sys_spec_Texture", "sys_spec_Particles" };
constexpr const char* groupNames[] = { "Low", "Medium", "High", "Very High" };
// Code Modification - Low Preset Full Spec: Low is the reference performance list, which starts from sys_spec_Full 1 (all twelve
// quality groups, shading and post processing included), not only the four groups the other presets move. The members and their
// CVars come from QualityGroups.h, generated by CMakeLists.txt from sys_spec_Full.cfg, so the pre-preset values can be restored.
constexpr const char* fullSpecGroup = "sys_spec_Full";
constexpr int lowPresetGroup = 1;
// End of Code Modification - Low Preset Full Spec
// Code Modification - Full Spec Presets: Every preset is a real sys_spec_Full level (Low 1, Medium 2, High 3, Very High 4), so
// all twelve quality groups follow the preset. Medium used to give back the pre-Low groups (the player's Very High shading, post
// processing, lights, volumetrics and water) and move only four groups, so Low -> Medium cost more than twice the GPU time
// (3.2 -> 7.6 ms at 4K with GI off).
bool FullSpecPreset(int group) { return group >= lowPresetGroup && group <= 4; }
// End of Code Modification - Full Spec Presets

// Code Modification - Graphics Preset Effects: Layer runtime effect switches over the native CVar groups.
constexpr bool useExtendedGraphicsPresets = true;
constexpr int configuredEffect = -1;
// Code Modification - Low Preset Full Spec: The preset neither sets nor compares this CVar; the value the quality groups or the
// player chose stays. Low uses it for anti-aliasing (the player's choice, with DLSS or without) and for the shadow and AO switches
// that the reference list leaves to sys_spec_Full 1.
constexpr int untouchedEffect = -2;
// End of Code Modification - Low Preset Full Spec
struct GraphicsEffect
{
	const char* name;
	int low;
	int medium;
	// Code Modification - Full Spec Presets: High and Very High give back the value captured before the first preset unless a
	// row sets its own value (the GI performance levels).
	int high = configuredEffect;
	int veryHigh = configuredEffect;
	// End of Code Modification - Full Spec Presets
};
constexpr GraphicsEffect graphicsEffects[] = {
	{ "e_VolumetricFog", 0, untouchedEffect }, // Code Modification - Full Spec Presets: from sys_spec 2
	{ "r_VolumetricClouds", 0, 0 },
	// Code Modification - Low Preset Screen Space Shadows: Low forces both off even when sys_spec_Full is already 1, because the
	// group callback only writes its members on a change and system.cfg turns both on after the groups load. Medium writes 1;
	// High and Very High give back the values captured before the first preset (system.cfg: both 1), so neither stays at 0.
	{ "r_DrawNearShadows", 0, 1 },
	{ "r_ShadowsScreenSpace", 0, 1 },
	// End of Code Modification - Low Preset Screen Space Shadows
	// Code Modification - Preset Depth Of Field: sys_spec_PostProcessing writes r_DepthOfField 2 (time of day and game driven DoF)
	// at its default level and at 1, 2 and 4, and the renderer default is 2 too (Renderer.h DOF_DEFAULT_VAL), so Low and Medium
	// kept the blur. Both write 0; High and Very High give back the value captured before the first preset. Nothing re-applies
	// the group on level load, so no guard is needed.
	{ "r_DepthOfField", 0, 0 },
	// End of Code Modification - Preset Depth Of Field
	{ "r_SelfShadowsLocalLights", untouchedEffect, 0 }, // Code Modification - Low Preset Full Spec
	{ "r_WaterVolumePlanarReflection", 0, 0 },
	{ "r_OceanPlanarReflection", 0, 0 },
	{ "r_ssdo", 0, untouchedEffect }, // Code Modification - Full Spec Presets: from sys_spec 2
	{ "r_HeightMapAO", untouchedEffect, untouchedEffect }, // Code Modification - Low Preset Full Spec, Full Spec Presets
	{ "r_AntialiasingMode", untouchedEffect, untouchedEffect, untouchedEffect, untouchedEffect }, // Code Modification - Low Preset Full Spec, Full Spec Presets: never the preset's
	// Code Modification - Low Preset Full Spec: The rest of the reference performance list. Motion blur and the probe host AO are
	// off there. Every GI system gets its cheapest performance level; only the active system reads its own, so the others cost
	// nothing and are already set when the player switches systems. Higher presets give back the values captured before the first
	// preset.
	// Code Modification - Full Spec Presets: Motion blur and the probe host AO come from the sys_spec 2 values. Each GI system
	// gets a middle performance level: 2 is fewer rays per probe (Probe GI, 0-3), half the rays per update (Surfel GI, 0-4), the
	// half-resolution gather (SRC, 0-4) and a quarter update rate (WRC, 0-3).
	{ "r_MotionBlur", 0, untouchedEffect },
	{ "e_ti_ProbeGI_NativeAO", 0, untouchedEffect },
	{ "e_ti_ProbeGI_AOMethod", 0, untouchedEffect },
	// Code Modification - Full Spec Presets: One cheap-to-expensive step per preset; High uses level 1 (same look once converged)
	// and Very High level 0, the original path.
	{ "e_ti_ProbeGI_Performance", 3, 2, 1, 0 },
	{ "e_ti_SurfelGI_Performance", 4, 2, 1, 0 },
	{ "e_ti_SRC_Performance", 4, 2, 1, 0 },
	{ "e_ti_WRC_Performance", 3, 2, 1, 0 }
	// End of Code Modification - Full Spec Presets
	// End of Code Modification - Full Spec Presets
	// End of Code Modification - Low Preset Full Spec
};

int GraphicsEffectValue(const GraphicsEffect& effect, int group, int configured)
{
	// Code Modification - Full Spec Presets: High and Very High read their own columns.
	const int value = group == 1 ? effect.low : group == 2 ? effect.medium : group == 3 ? effect.high : effect.veryHigh;
	// End of Code Modification - Full Spec Presets
	// Code Modification - Low Preset Full Spec: Callers skip untouchedEffect.
	if (value == untouchedEffect)
		return untouchedEffect;
	// End of Code Modification - Low Preset Full Spec
	return value == configuredEffect ? configured : value;
}
// End of Code Modification - Graphics Preset Effects
// Code Modification - Reflection Presets: Order by quality and leave animated characters under player control.
struct ReflectionPreset
{
	const char* name;
	float scale;
	int cameraDistance;
	int rayDistance;
	int sunShadow;
	int hitLighting;
	int vegetation;
	int terrainStep;
};

constexpr ReflectionPreset reflectionPresets[] = {
	{ "Maximum FPS", .25f, 24, 16, 0, 0, 0, 4 },
	{ "Performance", .50f, 32, 24, 0, 1, 1, 2 },
	{ "Balanced Quality", .67f, 40, 28, 1, 1, 1, 1 },
	{ "Maximum Quality", 1.00f, 48, 32, 1, 1, 1, 1 }
};

struct Setting { const char* name; float value; };

std::array<Setting, 16> ReflectionSettings(const ReflectionPreset& preset)
{
	return {{
		{ "r_RT_Reflections_Backend", 0 },
		{ "r_RT_Reflections_Denoiser", 2 },
		{ "r_RT_Reflections_Debug", 0 },
		{ "r_RT_Reflections_MinSmoothness", .40f },
		{ "r_RT_Reflections_ResolutionScale", preset.scale },
		{ "r_RT_Reflections_Samples", 1 },
		{ "r_RT_Reflections_MaxCameraDistance", float(preset.cameraDistance) },
		{ "r_RT_Reflections_MaxRayDistance", float(preset.rayDistance) },
		{ "r_RT_Reflections_SunShadowRay", float(preset.sunShadow) },
		{ "r_RT_Reflections_HitIndirect", float(preset.hitLighting) },
		{ "r_RT_Reflections_HitSpecular", float(preset.hitLighting) },
		{ "r_RT_Reflections_HitEnvironmentFallback", 1 },
		{ "r_RT_Reflections_VoxelFallback", 0 },
		{ "r_RT_Reflections_Vegetation", float(preset.vegetation) },
		{ "r_RT_Reflections_Terrain", 1 },
		{ "r_RT_Reflections_TerrainStep", float(preset.terrainStep) }
	}};
}

// End of Code Modification - Reflection Presets

constexpr const char* toggle[] = { "Off", "On" };
constexpr const char* aa[] = { "Off", "SMAA 1X", "SMAA 1TX", "SMAA 2TX", "TSAA" };
constexpr const char* diffuseNames[] = { "Basic Diffuse GI", "Advanced Diffuse GI", "Probe GI" };
constexpr const char* reflectionNames[] = { "Default / Environment", "Voxel", "Ray Tracing" };
constexpr const char* methods[] = { "Volumetric Probes", "Surface Radiosity", "Screen Probe Gather" };
constexpr const char* aoModes[] = { "SSDO", "CTAO", "GT-SSDO", "Reference", "RTAO (ray traced)" };
// Code Modification - Ray Traced AO Rows
constexpr const char* rtaoPartners[] = { "Off (rays only)", "RTAO + GT-SSDO", "RTAO + SSDO", "RTAO + CTAO" };
constexpr const char* rtaoQuality[] = { "Half resolution, checkerboard", "Half resolution", "Full resolution" };
// End of Code Modification - Ray Traced AO Rows
constexpr const char* aoSwitch[] = { "Renderer settings", "Off", "On" };
constexpr const char* rtBackend[] = { "Software", "Prefer hardware DXR" };
constexpr const char* debugModes[] = { "Off", "Irradiance", "Cascades", "Irradiance (alias)", "Placement state", "Near surfaces", "Radiosity anchors" };
constexpr const char* debugShapes[] = { "Spheres", "Cubes" };
constexpr const char* cloudModes[] = { "Inherited", "Off", "On" };
// Code Modification - GI Off and Reflection Denoiser: Names of r_RT_Reflections_Denoiser 0..3 as the 3D engine documents them;
// 3 is NVIDIA NRD ReLAX, which falls back to 2 when the NRD libraries are missing.
constexpr const char* denoisers[] = { "Raw trace", "Fixed glossy + temporal", "Progressive glossy", "NVIDIA NRD ReLAX" };
// End of Code Modification - GI Off and Reflection Denoiser
constexpr const char* gatherSizes[] = { "Full", "Half" };
// Code Modification - Session GI Selectors: Values accepted by r_GI, r_GI_ProbeMethod and r_GI_Reflections; -1 follows the level.
// Code Modification - Session GI Renumbering: The console numbers are in display order (Off first) and no longer equal the saved
// enum values; SessionDiffuseMode and SessionReflections translate them exactly as CSvoManager does.
// Code Modification - GI Selector Order: The engine numbers the systems by cost and added World Radiance Cascades as 6.
constexpr int sessionGIValues[] = { -1, 0, 1, 2, 3, 4, 5, 6 }; // Level, Off, SVOGI Basic, SVOGI Advanced, Probe GI, Surfel GI, SRC, WRC
// End of Code Modification - GI Selector Order
constexpr int giOffSelection = 0;              // r_GI 0: the GI system stops, as if Total Illumination Active were cleared
constexpr int giReflectionsOffSelection = 0;   // r_GI_Reflections 0: the GI adds no specular at all
constexpr int giReflectionsVoxelSelection = 2; // r_GI_Reflections 2: Voxel, which needs the voxel GI data
constexpr int giReflectionsRTSelection = 3;    // r_GI_Reflections 3: Ray Traced, which also runs with GI Off
// End of Code Modification - Session GI Renumbering
constexpr const char* srcDebugModes[] = { "Off", "Irradiance (no AO)", "Probe coverage", "Distance LOD", "History", "Normal class" };
constexpr const char* surfelDebugModes[] = { "Off", "Surfels", "Coverage", "Variance / history", "Grid cascade" };
constexpr const char* surfelEstimators[] = { "Multi-scale mean", "Shared average" };
// Code Modification - GI Debug Rows: The same debug views the level's GI panel names; each Probe method lists only its own.
constexpr ChoiceEntry volumetricViews[] = { { 0, "Off" }, { 1, "Probe Spheres" }, { 2, "Valid Probes by Cascade" }, { 3, "Cached Irradiance" }, { 4, "Placement Status" } };
constexpr ChoiceEntry surfaceViews[] = { { 0, "Off" }, { 5, "Irradiance Near Surfaces" }, { 6, "Surface Radiosity Anchors" } };
constexpr ChoiceEntry screenViews[] = { { 0, "Off" }, { 7, "Screen Probe Placement" }, { 8, "Probe Radiance (raw)" }, { 9, "Radiance (spatial)" },
	{ 10, "Radiance (temporal)" }, { 11, "Ray Hit Type" }, { 12, "Hit Distance" }, { 13, "History Length" }, { 14, "Spatial Noise" }, { 15, "BVH Traversal Cost" } };
constexpr ChoiceEntry sphereColors[] = { { 0, "White" }, { 1, "Relocation" }, { 2, "Distance" }, { 3, "Backfaces" }, { 4, "Irradiance" }, { 5, "State" }, { 6, "Age" } };
constexpr ChoiceEntry wrcViews[] = { { 0, "Off" }, { 1, "Voxel Albedo" }, { 2, "Voxel Normal" }, { 3, "Voxels Along View Rays" }, { 4, "Lit Voxel Radiance" }, { 5, "Nearest Probe Irradiance" } };
constexpr ChoiceEntry rtViews[] = { { 0, "Off" }, { 1, "Hit Mask" }, { 2, "Instance Colours" }, { 3, "Hit Distance" }, { 4, "Hit Normal" }, { 5, "BVH Nodes Visited" }, { 6, "Hit Albedo" }, { 7, "Hit UVs" } };
// End of Code Modification - GI Debug Rows
// End of Code Modification - Session GI Selectors
// Code Modification - DLSS Upscaler: r_DLSS_QualityPreset 0..5 and the r_DLSS_Status value that means the runtime is usable.
constexpr const char* upscalers[] = { "Native", "NVIDIA DLSS" };
constexpr const char* dlssQualities[] = { "Custom", "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance" };
constexpr int dlssReadyStatus = 7;
constexpr int dlssDefaultCustomScale = 65;
// End of Code Modification - DLSS Upscaler
// Code Modification - DLSS Reflex and Frame Generation: r_DLSS_FG values in menu order (-1 is dynamic) and r_DLSS_Reflex names.
constexpr int frameGenerationValues[] = { 0, 2, 3, 4, -1 };
constexpr const char* reflexModes[] = { "Off", "On", "On + Boost" };
// End of Code Modification - DLSS Reflex and Frame Generation

ICVar* CVar(const char* name)
{
	return gEnv->pConsole->GetCVar(name);
}

int ReadInt(const char* name, int fallback = 0)
{
	const ICVar* var = CVar(name);
	return var ? var->GetIVal() : fallback;
}

// Code Modification - DLSS Upscaler: DLSS replaces the native temporal AA and the custom resolution while it is on, so
// the native rows are hidden instead of left editable without effect. The renderer publishes r_DLSS_Status.
bool DLSSAvailable()
{
	return CVar("r_DLSS_Enable") && ReadInt("r_DLSS_Status") == dlssReadyStatus;
}

bool DLSSEnabled()
{
	return DLSSAvailable() && ReadInt("r_DLSS_Enable") > 0;
}
// End of Code Modification - DLSS Upscaler

// Code Modification - DLSS Reflex and Frame Generation: The frame generation plugin loads only on D3D12 and only when
// r_DLSS_FG != 0 at boot; the renderer reports 0 in r_DLSS_FrameGenMax otherwise.
bool FrameGenerationAvailable()
{
	return gEnv->pRenderer->GetRenderType() == ERenderType::Direct3D12 && CVar("r_DLSS_FG") && ReadInt("r_DLSS_FrameGenMax") >= 2;
}

bool FrameGenerationAllowed(int value)
{
	return value == 0 || (FrameGenerationAvailable() && (value == -1 || value <= ReadInt("r_DLSS_FrameGenMax")));
}
// End of Code Modification - DLSS Reflex and Frame Generation

ITimeOfDay* TimeOfDay()
{
	return gEnv->p3DEngine ? gEnv->p3DEngine->GetTimeOfDay() : nullptr;
}

// Code Modification - Lighting ABI: The deployed branch predates the probe method field.
struct LegacyLighting
{
	int diffuseMode;
	Reflection reflections;
	int ssr;
	float depth;
	bool preserveComposition;
	bool preserveFullDiffuse;
	int cloudShadows;
};

static_assert(sizeof(LegacyLighting) == sizeof(Lighting));
static_assert(offsetof(LegacyLighting, preserveComposition) == offsetof(Lighting, preserveLegacyReflectionComposition));
static_assert(offsetof(LegacyLighting, preserveFullDiffuse) == offsetof(Lighting, preserveLegacyFullDiffuse));
static_assert(offsetof(LegacyLighting, cloudShadows) == offsetof(Lighting, voxelReflectionCloudShadows));

bool HasProbeMethods()
{
	return CVar("e_ti_ProbeGI_ScreenTraces") != nullptr;
}

Lighting ReadLighting(ITimeOfDay& time)
{
	const auto* authored = time.GetLevelIndirectLighting();
	const Lighting inherited = authored ? Lighting{} : time.GetInheritedLevelIndirectLighting();
	const auto& raw = authored ? *authored : inherited;
	if (HasProbeMethods())
		return raw;

	LegacyLighting old{};
	std::memcpy(&old, &raw, sizeof(old));
	Lighting result;
	result.diffuseMode = old.diffuseMode;
	result.reflections = old.reflections;
	result.ssr = old.ssr;
	result.ssDepthTrace = old.depth;
	result.preserveLegacyReflectionComposition = old.preserveComposition != 0;
	result.preserveLegacyFullDiffuse = old.preserveFullDiffuse != 0;
	result.probeMethod = Probe::VolumetricProbes;
	result.voxelReflectionCloudShadows = old.cloudShadows;
	return result;
}

bool WriteLighting(ITimeOfDay& time, const Lighting& next)
{
	if (HasProbeMethods())
		return time.SetLevelIndirectLighting(&next);

	const auto* authored = time.GetLevelIndirectLighting();
	const Lighting inherited = authored ? Lighting{} : time.GetInheritedLevelIndirectLighting();
	const auto& input = authored ? *authored : inherited;
	LegacyLighting old{};
	std::memcpy(&old, &input, sizeof(old));
	old.diffuseMode = next.diffuseMode;
	old.reflections = next.reflections;
	old.ssr = next.ssr;
	old.depth = next.ssDepthTrace;
	old.preserveComposition = next.preserveLegacyReflectionComposition;
	old.preserveFullDiffuse = next.preserveLegacyFullDiffuse;
	old.cloudShadows = next.voxelReflectionCloudShadows;
	Lighting wire;
	std::memcpy(&wire, &old, sizeof(wire));
	return time.SetLevelIndirectLighting(&wire);
}
// End of Code Modification - Lighting ABI

bool SvoApplied()
{
	return ReadInt("e_svoEnabled", 1) && ReadInt("e_svoTI_Active") > 0 && ReadInt("e_svoTI_Apply") != 0 && ReadInt("e_svoRender") != 0;
}

// Code Modification - Session GI Selectors: The session CVars take precedence over the level settings, exactly as the
// 3D engine resolves them, so every row that depends on the GI system or reflection method follows the effective choice.
// Code Modification - Session GI Renumbering: Console value to saved enum value, -1 for the level or any invalid value (which the 3D
// engine also ignores). A level with the Total Illumination Active checkbox cleared resolves to Off, like r_GI 0.
int SessionDiffuseMode(int consoleValue)
{
	switch (consoleValue)
	{
	case 0: return int(Diffuse::Off);
	case 1: return int(Diffuse::Basic);
	case 2: return int(Diffuse::Advanced);
	case 3: return int(Diffuse::ProbeGI);
	// Code Modification - GI Selector Order
	case 4: return int(Diffuse::SurfelGI);
	case 5: return int(Diffuse::SplitRadianceCascades);
	case 6: return int(Diffuse::WorldRadianceCascades);
	// End of Code Modification - GI Selector Order
	default: return -1;
	}
}

// Code Modification - Selector Start Value: The r_GI number of a level's saved system, so stepping starts from what is on screen.
int ConsoleDiffuseValue(int mode)
{
	for (int value : sessionGIValues)
		if (value >= 0 && SessionDiffuseMode(value) == mode)
			return value;
	return giOffSelection;
}
// End of Code Modification - Selector Start Value

int SessionReflections(int consoleValue)
{
	switch (consoleValue)
	{
	case 0: return int(Reflection::Off);
	case 1: return int(Reflection::Default);
	case 2: return int(Reflection::Voxel);
	case 3: return int(Reflection::RayTracing);
	default: return -1;
	}
}

bool LevelGIActive()
{
	ITimeOfDay* time = TimeOfDay();
	return !time || time->GetTotalIlluminationParams().active;
}

int LevelDiffuseMode(const Lighting& lighting)
{
	return LevelGIActive() ? lighting.diffuseMode : int(Diffuse::Off);
}

int EffectiveDiffuseMode(const Lighting& lighting)
{
	const int session = SessionDiffuseMode(ReadInt("r_GI", -1));
	return session >= 0 ? session : LevelDiffuseMode(lighting);
}

bool GIOff()
{
	const int session = SessionDiffuseMode(ReadInt("r_GI", -1));
	return session >= 0 ? session == int(Diffuse::Off) : !LevelGIActive();
}
// End of Code Modification - Session GI Renumbering

Probe EffectiveProbeMethod(const Lighting& lighting)
{
	const int session = ReadInt("r_GI_ProbeMethod", -1);
	return session >= 0 && session <= int(Probe::ScreenProbeGather) ? Probe(session) : lighting.probeMethod;
}

Reflection EffectiveReflections(const Lighting& lighting)
{
	// Code Modification - Session GI Renumbering: Off (from the console or saved in the level) runs the Default path with only the
	// engine's own reflections, and the 3D engine replaces Voxel by Default while GI is Off because no voxel data exists then.
	// Ray Tracing keeps working with GI Off.
	const int session = SessionReflections(ReadInt("r_GI_Reflections", -1));
	Reflection method = session >= 0 ? Reflection(session) : lighting.reflections;
	if (method == Reflection::Off)
		method = Reflection::Default;
	return method == Reflection::Voxel && GIOff() ? Reflection::Default : method;
	// End of Code Modification - Session GI Renumbering
}

const char* GISystemName(int mode)
{
	switch (mode)
	{
	case 0: return "SVOGI Basic";
	case 1: return "SVOGI Advanced";
	case 2: return "Legacy Full GI";
	case 3: return "Probe GI";
	case 4: return "Split Radiance Cascades";
	case 5: return "Surfel GI";
	case int(Diffuse::WorldRadianceCascades): return "World Radiance Cascades"; // Code Modification - GI Selector Order
	case int(Diffuse::Off): return "Off"; // Code Modification - Session GI Renumbering: Takes the saved enum value, not the console value.
	default: return "Unknown";
	}
}
// End of Code Modification - Session GI Selectors

int DiffuseSelection(const Lighting& lighting)
{
	if (lighting.diffuseMode == int(Diffuse::ProbeGI))
		return 2;
	return lighting.diffuseMode == int(Diffuse::Advanced) ? 1 : 0;
}

ISvoRenderer::SReflectionStatus ReadReflectionStatus()
{
	const auto* svo = gEnv->pRenderer->GetISvoRenderer();
	return svo ? svo->GetReflectionStatus() : ISvoRenderer::SReflectionStatus{};
}

const char* ReflectionBackend()
{
	if (!SvoApplied())
		return "Inactive (Total Illumination off)";
	const auto status = ReadReflectionStatus();
	if (status.method != uint8(Reflection::RayTracing) || status.diffuseMode != ReadInt("e_svoTI_IntegrationMode"))
		return "Pending renderer readback";
	switch (status.backend)
	{
	case ISvoRenderer::EReflectionBackend::Software: return "Software BVH";
	case ISvoRenderer::EReflectionBackend::DXR: return "Hardware DXR";
	case ISvoRenderer::EReflectionBackend::WarmingUp: return "Warming up";
	default: return "Unavailable";
	}
}

bool Editable(const char* name)
{
	const auto* var = CVar(name);
	// Code Modification - Graphics Preset Effects: The frame setup reads the fog switch live.
	const bool liveFog = std::strcmp(name, "e_VolumetricFog") == 0;
	return var && !(var->GetFlags() & VF_READONLY) && (liveFog || !(var->GetFlags() & VF_REQUIRE_APP_RESTART));
}

int ScalePercent()
{
	const int width = ReadInt("r_CustomResWidth");
	const int height = ReadInt("r_CustomResHeight");
	const int outWidth = gEnv->pRenderer->GetOverlayWidth();
	const int outHeight = gEnv->pRenderer->GetOverlayHeight();
	if (outWidth <= 0 || outHeight <= 0 || (!width && !height))
		return 100;
	const float x = width ? 100.f * width / outWidth : 100.f;
	const float y = height ? 100.f * height / outHeight : 100.f;
	return std::abs(x - y) < 1.f ? int(std::lround(x)) : -1;
}

// Code Modification - Preset Group Detection: The native real value of a quality group (GetRealIVal) compares every member with
// its .cfg value, so a level read as Custom whenever a member differed for a reason that is not a player change: the presets
// write their own effect values over members of the Shadows and Shading groups (r_DrawNearShadows, r_ShadowsScreenSpace, r_ssdo),
// and the console refuses to let a group overwrite a member that system.cfg set (VF_WASINCONFIG with VF_SYSSPEC_OVERWRITE, see
// CXConsole::LoadConfigVar), so e_ShadowsMaxTexRes, e_ShadowsPoolSize and r_DrawNearZRange keep their system.cfg values. The level
// is matched here against what the group and the preset actually write: the .cfg value, or the preset's own effect value, and
// members protected by system.cfg are left out because no group can change them. Any other member that differs still reads Custom.
struct GroupLevelValues
{
	struct Entry
	{
		string name;
		string value;
	};
	int defaultLevel = -1;
	std::vector<Entry> defaults;
	std::vector<std::pair<int, std::vector<Entry>>> levels;
	bool loaded = false;
};

const GroupLevelValues& LoadGroupLevels(const char* group)
{
	static std::vector<std::pair<string, GroupLevelValues>> cache;
	for (const auto& item : cache)
		if (item.first == group)
			return item.second;
	cache.emplace_back(group, GroupLevelValues{});
	GroupLevelValues& result = cache.back().second;
	ICryPak* pak = gEnv->pCryPak;
	FILE* file = pak ? pak->FOpen(string().Format("%%ENGINE%%/Config/CVarGroups/%s.cfg", group).c_str(), "rb") : nullptr;
	if (!file)
		return result;
	std::vector<char> text(pak->FGetSize(file) + 1, 0);
	pak->FReadRawAll(text.data(), text.size() - 1, file);
	pak->FClose(file);
	std::vector<GroupLevelValues::Entry>* section = nullptr;
	const char* cursor = text.data();
	while (*cursor)
	{
		const char* end = cursor;
		while (*end && *end != '\n')
			++end;
		string line(cursor, end);
		cursor = *end ? end + 1 : end;
		const size_t comment = line.find(';');
		if (comment != string::npos)
			line = line.substr(0, comment);
		line.Trim();
		if (line.empty())
			continue;
		if (line[0] == '[')
		{
			const string tag = line.substr(1, line.find(']') - 1);
			if (tag == "default")
				section = &result.defaults;
			else
			{
				result.levels.emplace_back(std::atoi(tag.c_str()), std::vector<GroupLevelValues::Entry>{});
				section = &result.levels.back().second;
			}
			continue;
		}
		const size_t equals = line.find('=');
		if (equals == string::npos || !section)
			continue;
		string key = line.substr(0, equals);
		string value = line.substr(equals + 1);
		key.Trim();
		value.Trim();
		if (key.empty() && section == &result.defaults)
			result.defaultLevel = std::atoi(value.c_str());
		else if (!key.empty())
			section->push_back({key, value});
	}
	result.loaded = result.defaultLevel >= 0;
	return result;
}

bool SameValue(const ICVar& var, const string& value)
{
	switch (var.GetType())
	{
	case ECVarType::Int:
	case ECVarType::Int64:
		return var.GetIVal() == std::atoi(value.c_str());
	case ECVarType::Float:
		return std::fabs(var.GetFVal() - float(std::atof(value.c_str()))) < 1e-4f;
	default:
		return stricmp(var.GetString(), value.c_str()) == 0;
	}
}

// Settings the presets never decide: the player keeps them (see the Low preset) and DLSS owns AA while it is on.
bool PresetIgnores(const char* name)
{
	return stricmp(name, "r_AntialiasingMode") == 0 || stricmp(name, "r_Width") == 0 || stricmp(name, "r_Height") == 0
		|| stricmp(name, "r_Driver") == 0 || stricmp(name, "r_VSync") == 0 || strnicmp(name, "r_DLSS", 6) == 0;
}

// 1 when the group's members hold level 'level' as the group plus the preset of that level write it, 0 when one differs, -1 when
// the group .cfg could not be read (the caller falls back to the native real value).
int GroupLevelMatches(const char* group, int level, const std::array<int, CRY_ARRAY_COUNT(graphicsEffects)>& baseline,
	bool haveBaseline)
{
	const GroupLevelValues& values = LoadGroupLevels(group);
	if (!values.loaded)
		return -1;
	const std::vector<GroupLevelValues::Entry>* overrides = nullptr;
	for (const auto& item : values.levels)
		if (item.first == level && level != values.defaultLevel)
			overrides = &item.second;
	if (level != values.defaultLevel && !overrides)
		return 0;
	const auto check = [&](const GroupLevelValues::Entry& entry)
	{
		if (overrides && &entry >= values.defaults.data() && &entry < values.defaults.data() + values.defaults.size())
			for (const auto& other : *overrides)
				if (stricmp(other.name.c_str(), entry.name.c_str()) == 0)
					return true; // The level section replaces this default.
		const ICVar* var = CVar(entry.name.c_str());
		if (!var || PresetIgnores(entry.name.c_str()))
			return true;
		if ((var->GetFlags() & VF_WASINCONFIG) && (var->GetFlags() & VF_SYSSPEC_OVERWRITE))
			return true;
		if (SameValue(*var, entry.value))
			return true;
		if (useExtendedGraphicsPresets)
			for (size_t i = 0; i < CRY_ARRAY_COUNT(graphicsEffects); ++i)
				if (stricmp(graphicsEffects[i].name, entry.name.c_str()) == 0)
				{
					const int wanted = GraphicsEffectValue(graphicsEffects[i], level, haveBaseline ? baseline[i] : var->GetIVal());
					return wanted != untouchedEffect && var->GetIVal() == wanted;
				}
		return false;
	};
	for (const auto& entry : values.defaults)
		if (!check(entry))
			return 0;
	if (overrides)
		for (const auto& entry : *overrides)
			if (!check(entry))
				return 0;
	return 1;
}
// End of Code Modification - Preset Group Detection

// Code Modification - Graphics Preset Effects: Match live effect values alongside the native group state.
int MatchedPreset(const std::array<int, CRY_ARRAY_COUNT(graphicsEffects)>& baseline, bool haveBaseline)
{
	for (int index = 0; index < int(CRY_ARRAY_COUNT(presets)); ++index)
	{
		const auto& preset = presets[index];
		bool matches = true;
		// Code Modification - Low Preset Full Spec: Low is matched on the requested group values. The effects Low switches off
		// (r_ssdo, r_DrawNearShadows, motion blur) are members of the Shading, Shadows and Post Processing groups, so the native
		// real value of those groups never reads 1 while Low is applied; the effects are compared one by one below.
		// Code Modification - Full Spec Presets: Every preset is matched the same way, on its sys_spec_Full level and the members.
		if (FullSpecPreset(preset.group) && Editable(fullSpecGroup))
		{
			matches = ReadInt(fullSpecGroup) == preset.group;
			for (size_t member = 0; member < groupFullMemberCount; ++member)
				if (CVar(groupFull[member]))
					matches &= ReadInt(groupFull[member]) == preset.group;
		}
		// End of Code Modification - Full Spec Presets
		// Code Modification - Preset Group Detection: The four detail groups hold the preset level, matched against what the
		// group and the preset write (Low included, so a member changed after Low reads Custom too).
		for (const char* name : groups)
		{
			const auto* var = CVar(name);
			const int match = var ? GroupLevelMatches(name, preset.group, baseline, haveBaseline) : 0;
			matches &= var && var->GetIVal() == preset.group && (match < 0 ? var->GetRealIVal() == preset.group : match > 0);
		}
		// End of Code Modification - Preset Group Detection
		// End of Code Modification - Low Preset Full Spec
		if (useExtendedGraphicsPresets)
		{
			for (size_t i = 0; i < baseline.size(); ++i)
			{
				const auto& effect = graphicsEffects[i];
				const int current = ReadInt(effect.name);
				// Code Modification - DLSS Upscaler: DLSS keeps native AA off, so AA does not decide the preset meanwhile.
				if (std::strcmp(effect.name, "r_AntialiasingMode") == 0 && DLSSEnabled())
					continue;
				// End of Code Modification - DLSS Upscaler
				// Code Modification - Low Preset Full Spec: An untouched effect does not decide the preset.
				const int wanted = GraphicsEffectValue(effect, preset.group, haveBaseline ? baseline[i] : current);
				if (Editable(effect.name) && wanted != untouchedEffect)
					matches &= current == wanted;
				// End of Code Modification - Low Preset Full Spec
			}
		}
		if (matches)
			return index;
	}
	return -1;
}
// End of Code Modification - Graphics Preset Effects

int MatchedReflectionPreset()
{
	auto* time = TimeOfDay();
	if (!time || !SvoApplied())
		return -1;
	const auto lighting = ReadLighting(*time);
	if (EffectiveReflections(lighting) != Reflection::RayTracing) // Code Modification - Session GI Selectors
		return -1;
	for (int i = 0; i < int(CRY_ARRAY_COUNT(reflectionPresets)); ++i)
	{
		const auto settings = ReflectionSettings(reflectionPresets[i]);
		if (std::all_of(settings.begin(), settings.end(), [](const Setting& setting)
		{
			const auto* var = CVar(setting.name);
			return var && std::abs(var->GetFVal() - setting.value) < .0001f;
		}))
			return i;
	}
	return -1;
}

void Box(IRenderAuxGeom& aux, float left, float top, float right, float bottom, ColorB color)
{
	const Vec3 triangles[] = {
		{left, top, 0}, {right, top, 0}, {right, bottom, 0},
		{left, top, 0}, {right, bottom, 0}, {left, bottom, 0}
	};
	aux.DrawTriangles(triangles, CRY_ARRAY_COUNT(triangles), color);
}
}

// Code Modification - Panel Mouse: Console arguments of the test commands write '_' for the spaces of a row label.
bool SameLabel(const char* label, const char* argument)
{
	for (; *label && *argument; ++label, ++argument)
		if (*label != *argument && !(*label == ' ' && *argument == '_'))
			return false;
	return !*label && !*argument;
}
// End of Code Modification - Panel Mouse

// Code Modification - Ambient Occlusion Rows: The AO state as the renderer reads it. 'enabled' and 'method' are the CVars the
// active view uses (r_ssdo / r_ssdoMethod, or e_ti_ProbeGI_NativeAO / e_ti_ProbeGI_AOMethod in the views with an AO profile);
// screenMethod is 0 SSDO, 1 CTAO, 2 GT-SSDO, 3 Reference.
struct AOState
{
	const char* enabled;
	const char* method;
	bool probeProfile;
	bool ray;
	bool screen;
	int screenMethod;
};
// r_RTAO_ScreenDetail: 1 GT-SSDO, 2 SSDO, 3 CTAO under the rays (ScreenSpaceObscurance.cpp:101); Reference cannot run there.
int AOPartnerMethod(int partner) { return partner == 2 ? 0 : (partner == 3 ? 1 : 2); }
int AOPartnerOf(int method) { return method == 0 ? 2 : (method == 1 ? 3 : 1); }
// End of Code Modification - Ambient Occlusion Rows

class CPerformanceDebug final : public Cry::IEnginePlugin, public IInputEventListener, public ISystemEventListener
{
	CRYINTERFACE_SIMPLE(Cry::IEnginePlugin)
	CRYGENERATE_SINGLETONCLASS_GUID(CPerformanceDebug, "Plugin_CryPerformanceDebug", "97ceae15-7d55-4906-8390-93b49363de4c"_cry_guid)

public:
	~CPerformanceDebug() override;
	bool Initialize(SSystemGlobalEnvironment& env, const SSystemInitParams&) override;
	bool OnInputEvent(const SInputEvent& event) override;
	int GetPriority() const override { return 100; }
	void OnSystemEvent(ESystemEvent event, UINT_PTR, UINT_PTR) override;
	void UpdateBeforeRender() override;

private:
	struct SavedVariable { const char* name; string value; bool group; };
	static void ConsoleCommand(IConsoleCmdArgs* args);
	// Code Modification - Menu Motion: 'immediate' skips the closing fade, for shutdown, level unload and leaving the editor game.
	void SetOpen(bool open, bool immediate = false);
	void StartFade(float target);
	float FadeValue() const;
	float ContentTop(int row) const;
	float RestOffset(int first) const { return ContentTop(first) - sectionHeight; }
	void ScrollToSection(int row);
	// End of Code Modification - Menu Motion
	void UpdateInputCapture();
	bool Navigate(EKeyId key);
	void BuildRows();
	void KeepFocusVisible();
	int VisibleEnd(int first) const;
	bool StartsSection(int row, int first) const;
	string Value(const Row& row) const;
	void Adjust(const Row& row, int direction);
	void CaptureVariable(const char* name, bool group = false);
	void SetVariable(const char* name, float value, bool group = false);
	void RestoreFullSpecGroups(); // Code Modification - Low Preset Full Spec
	// Code Modification - SVOGI Bounces
	// Code Modification - Ambient Occlusion Rows
	AOState ReadAO() const;
	void WriteAO(bool ray, bool screen, int screenMethod);
	// End of Code Modification - Ambient Occlusion Rows
	void ApplyAdvancedBounceDefault();
	void ReleaseAdvancedBounceDefault();
	// End of Code Modification - SVOGI Bounces
	void ApplyScale(int percent);
	// Code Modification - DLSS Upscaler
	void SetUpscaler(bool dlss);
	// End of Code Modification - DLSS Upscaler
	void SaveLighting(ITimeOfDay& time);
	void SetVoxel(const VoxelEntry& entry, float value); // Code Modification - Voxel GI Rows
	bool ApplyLighting(ITimeOfDay& time, const Lighting& next);
	void Restore();
	void Draw() const;
	// Code Modification - Scaleform Panel
	void ShowPanel();
	void HidePanel();
	void UpdatePanel();
	// Code Modification - Panel Mouse
	void HandleMouse();
	float SliderFraction(const Row& row) const;
	// End of Code Modification - Panel Mouse
	string Note() const;
	// End of Code Modification - Scaleform Panel
	void LogStatus();

	static CPerformanceDebug* s_instance;
	IInput* m_input = nullptr;
	IInputEventListener* m_previousInputListener = nullptr;
	IHardwareMouse* m_cursor = nullptr;
	bool m_flushingInput = false;
	bool m_registered = false;
	bool m_level = false;
	bool m_open = false;
	bool m_resetInput = false;
	bool m_savedLighting = false;
	bool m_hadAuthoredLighting = false;
	// Code Modification - Reflection Method Defaults: Remember the level's Default-mode SSR preference across Voxel and RT.
	int m_defaultSsr = -1;
	Lighting m_lightingBaseline;
	std::vector<SavedVariable> m_saved;
	std::vector<Row> m_rows;
	std::vector<std::pair<const VoxelEntry*, float>> m_savedVoxel; // Code Modification - Voxel GI Rows
	// Code Modification - Ambient Occlusion Rows: whether the view uses a GI AO profile, and the screen-space method kept while
	// Screen-space AO is off so turning it on again brings it back (-1 until one has been seen).
	bool m_probeAoView = false;
	int m_aoScreenMethod = -1;
	// End of Code Modification - Ambient Occlusion Rows
	bool m_raisedBounces = false; // Code Modification - SVOGI Bounces: the panel, not the player, set the Advanced default
	static constexpr float panelBottom = 928.f;
	static constexpr float sliderLeft = 160.f; // Code Modification - Panel Mouse
	static constexpr float sliderWidth = 192.f; // Code Modification - Panel Mouse: the track ends 7 units before the arrow buttons
	static constexpr float listTop = 112.f;
	static constexpr float listBottom = 855.f;
	static constexpr float rowHeight = 38.f;
	static constexpr float sectionHeight = 27.f;
	int m_focus = 0;
	int m_firstVisible = 0;
	int m_presetChoice = -1;
	// Code Modification - Graphics Preset Effects: High restores the configured effect values captured before the first preset.
	std::array<int, CRY_ARRAY_COUNT(graphicsEffects)> m_graphicsBaseline{};
	bool m_hasGraphicsBaseline = false;
	int m_reflectionPresetChoice = -1;
	// Code Modification - DLSS Upscaler: The native AA and custom resolution that DLSS replaced, reapplied when it is turned off.
	bool m_hasNativeUpscale = false;
	int m_nativeAntialiasing = 0;
	int m_nativeWidth = 0;
	int m_nativeHeight = 0;
	// End of Code Modification - DLSS Upscaler
	string m_message;
	// Code Modification - Scaleform Panel: The SWF instance while open, the last state sent and the list slot to row mapping.
	IUIElement* m_panel = nullptr;
	string m_panelData;
	string m_perfText;
	float m_perfTime = 0.f;
	std::vector<std::pair<int, float>> m_slots; // row index and top position of each visible row
	// Code Modification - Panel Mouse
	bool m_mouseDown = false;
	bool m_mousePressed = false;
	bool m_dragging = false;
	float m_dragOffset = 0.f;
	int m_sliderRow = -1; // row whose slider is being dragged
	Vec2 m_mouse = Vec2(-1.f, -1.f);
	Vec2 m_testMouse = Vec2(-1.f, -1.f); // set by "pd_menu mouse", replaces the real pointer for automated tests
	// End of Code Modification - Panel Mouse
	int m_useSwf = 1;
	int m_uiScale = 100;
	// End of Code Modification - Scaleform Panel
	// Code Modification - Menu Motion: Open/close fade and the animated scroll that brings a clicked category to the top. All of it
	// runs only while the panel exists; with the menu closed nothing here is updated.
	static constexpr float fadeSeconds = .2f;
	static constexpr float slidePixels = 24.f;
	static constexpr float scrollSeconds = .35f;
	float m_fadeFrom = 0.f;
	float m_fadeTarget = 0.f;
	float m_fadeStart = 0.f;
	bool m_closing = false; // the panel is fading out after the menu closed; input already went back to the game
	bool m_scrolling = false;
	float m_scrollFrom = 0.f; // list offset in pixels when the scroll started
	float m_scrollStart = 0.f;
	float m_thumbFrom = 0.f;
	float m_thumbHeightFrom = 0.f;
	bool m_pinned = false; // a category clicked near the end stays at the top, with empty space under the last row
	float m_drawnOffset = 0.f; // list offset, scroll bar thumb and headers of the last update
	float m_drawnThumb = 0.f;
	float m_drawnThumbHeight = 0.f;
	std::vector<std::pair<int, float>> m_headers; // first row of each drawn category header and its top
	// End of Code Modification - Menu Motion
	// Code Modification - Menu Feedback: The category header under the pointer gets a subtle highlight, and an arrow that was just
	// used shrinks briefly, so a click is acknowledged without a focus ring or a dimmed state.
	static constexpr float pressSeconds = .08f;
	int m_hoverHeader = -1; // first row of the category header under the pointer
	int m_pressRow = -1;
	int m_pressSide = 0; // -1 left arrow, 1 right arrow
	float m_pressTime = 0.f;
	void MarkPress(int row, int side)
	{
		m_pressRow = row;
		m_pressSide = side;
		m_pressTime = gEnv->pTimer->GetAsyncCurTime();
	}
	// End of Code Modification - Menu Feedback
};

CPerformanceDebug* CPerformanceDebug::s_instance = nullptr;

CPerformanceDebug::~CPerformanceDebug()
{
	if (!m_registered)
		return;
	SetOpen(false, true); // Code Modification - Menu Motion
	if (m_input && m_input == gEnv->pInput)
		m_input->RemoveEventListener(this);
	gEnv->pConsole->RemoveCommand("pd_menu");
	// Code Modification - Scaleform Panel
	gEnv->pConsole->UnregisterVariable("pd_menu_swf", true);
	gEnv->pConsole->UnregisterVariable("pd_ui_scale", true);
	// End of Code Modification - Scaleform Panel
	gEnv->pSystem->GetISystemEventDispatcher()->RemoveListener(this);
	s_instance = nullptr;
}

bool CPerformanceDebug::Initialize(SSystemGlobalEnvironment& env, const SSystemInitParams&)
{
	if (env.IsDedicated() || !env.pConsole) // Code Modification - Sandbox Game Mode: the menu also works in the editor while playing
		return true;

	s_instance = this;
	m_registered = true;
	env.pSystem->GetISystemEventDispatcher()->RegisterListener(this, "Performance Debug");
	REGISTER_COMMAND("pd_menu", &ConsoleCommand, VF_NULL,
		"Performance Debug: toggle|open|close|status|up|down|wheelup|wheeldown|left|right|restore|focus <row label>.");
	// Code Modification - Scaleform Panel
	REGISTER_CVAR2("pd_menu_swf", &m_useSwf, 1, VF_NULL, "Performance Debug panel: 1 Scaleform UI (Libs/UI PerformanceDebug), 0 debug geometry overlay. Applied when the menu opens.");
	REGISTER_CVAR2("pd_ui_scale", &m_uiScale, 100, VF_NULL, "Performance Debug panel size in percent of the screen-height based size (Scaleform panel).");
	// End of Code Modification - Scaleform Panel
	m_input = env.pInput;
	if (m_input)
		m_input->AddEventListener(this);
	EnableUpdate(EUpdateStep::BeforeRender, true);
	#if defined(_RELEASE)
	CryLogAlways("Performance Debug: native Win64 Release plugin initialized");
#else
	CryLogAlways("Performance Debug: native Win64 Profile plugin initialized");
#endif
	return true;
}

void CPerformanceDebug::OnSystemEvent(ESystemEvent event, UINT_PTR wparam, UINT_PTR)
{
	if (event == ESYSTEM_EVENT_LEVEL_PRECACHE_END || event == ESYSTEM_EVENT_LEVEL_GAMEPLAY_START)
		m_level = true;
	else if (event == ESYSTEM_EVENT_LEVEL_UNLOAD_START)
	{
		SetOpen(false, true); // Code Modification - Menu Motion
		m_level = false;
		m_savedLighting = false;
		m_savedVoxel.clear(); // Code Modification - Voxel GI Rows
		m_raisedBounces = false; // Code Modification - SVOGI Bounces
		// Code Modification - Reflection Method Defaults: Do not carry another level's SSR preference into this one.
		m_defaultSsr = -1;
		// Level-owned overrides and the shared TI gate are reset by the level loader.
		m_saved.erase(std::remove_if(m_saved.begin(), m_saved.end(), [](const SavedVariable& value)
		{
			return std::strcmp(value.name, "e_svoTI_Apply") == 0 || std::strcmp(value.name, "e_svoTI_Active") == 0;
		}), m_saved.end());
	}
	// Code Modification - Sandbox Game Mode: Leaving the game closes the menu and gives the level back as it was, so a debug
	// choice is never saved with it from the editor.
	else if (event == ESYSTEM_EVENT_EDITOR_GAME_MODE_CHANGED)
	{
		if (wparam)
			m_level = true;
		else
		{
			SetOpen(false, true); // Code Modification - Menu Motion
			if (m_savedLighting || !m_saved.empty() || !m_savedVoxel.empty())
				Restore();
		}
	}
	// End of Code Modification - Sandbox Game Mode
	else if ((event == ESYSTEM_EVENT_CHANGE_FOCUS && !wparam)
		|| event == ESYSTEM_EVENT_FULL_SHUTDOWN || event == ESYSTEM_EVENT_FAST_SHUTDOWN)
		SetOpen(false, true); // Code Modification - Menu Motion
}

void CPerformanceDebug::SetOpen(bool open, bool immediate)
{
	// Code Modification - Menu Motion: A fading panel is unloaded at once when the game needs it gone.
	if (!open && immediate && m_closing)
	{
		m_closing = false;
		HidePanel();
	}
	// End of Code Modification - Menu Motion
	// Code Modification - Sandbox Game Mode: The panel only exists while playing, also when opened from the console.
	if (m_open == open || (open && gEnv->IsEditor() && !gEnv->IsEditorGameMode()))
		return;
	// End of Code Modification - Sandbox Game Mode
	m_open = open;
	m_resetInput = true;
	if (open)
	{
		m_message.clear();
		// Code Modification - Menu Motion: Opening during the closing fade reverses it on the panel that is still loaded.
		if (m_closing)
			m_closing = false;
		else
		{
			m_fadeFrom = m_fadeTarget = 0.f;
			ShowPanel(); // Code Modification - Scaleform Panel
		}
		StartFade(1.f);
		// End of Code Modification - Menu Motion
	}
	else
	{
		// Code Modification - Menu Motion: Input and the cursor go back to the game now; only the picture fades out, and
		// UpdateBeforeRender unloads the panel when the fade ends.
		m_scrolling = false;
		if (m_panel && !immediate)
		{
			m_closing = true;
			StartFade(0.f);
		}
		else
			HidePanel(); // Code Modification - Scaleform Panel
		// End of Code Modification - Menu Motion
		if (m_input && m_input == gEnv->pInput && m_input->GetExclusiveListener() == this)
			m_input->SetExclusiveListener(m_previousInputListener);
		m_previousInputListener = nullptr;
		if (m_cursor && m_cursor == gEnv->pHardwareMouse)
			m_cursor->DecrementCounter();
		m_cursor = nullptr;
	}
}

// Code Modification - Menu Input Capture: Own raw input while the menu is open and balance cursor ownership.
void CPerformanceDebug::UpdateInputCapture()
{
	if (m_resetInput && m_input)
	{
		// Let the game receive synthetic releases for keys held before the menu opened.
		m_flushingInput = true;
		m_input->ClearKeyState();
		m_flushingInput = false;
		m_resetInput = false;
	}
	if (!m_open)
		return;
	if (m_input && m_input->GetExclusiveListener() != this)
	{
		m_previousInputListener = m_input->GetExclusiveListener();
		m_input->SetExclusiveListener(this);
	}
	if (!m_cursor && gEnv->pHardwareMouse)
	{
		m_cursor = gEnv->pHardwareMouse;
		m_cursor->IncrementCounter();
	}
}
// End of Code Modification - Menu Input Capture

bool CPerformanceDebug::OnInputEvent(const SInputEvent& event)
{
	if (m_flushingInput)
		return false;
	// Code Modification - Sandbox Game Mode: While editing, every key belongs to the editor.
	if (gEnv->IsEditor() && !gEnv->IsEditorGameMode())
		return false;
	// End of Code Modification - Sandbox Game Mode
	if (event.deviceType == eIDT_Keyboard && event.keyId == eKI_I)
	{
		if (gEnv->pConsole->IsOpened())
			return false;
		if (event.state == eIS_Pressed && gEnv->pRenderer)
			SetOpen(!m_open);
		return true;
	}
	if (!m_open || event.keyId >= eKI_SYS_Commit)
		return false;
	// Code Modification - Movement Passthrough: Let GameSDK process movement presses and releases while mouse look stays captured.
	if (event.deviceType == eIDT_Keyboard
		&& (event.keyId == eKI_W || event.keyId == eKI_A || event.keyId == eKI_S || event.keyId == eKI_D))
		return false;
	// End of Code Modification - Movement Passthrough

	if (event.state == eIS_Pressed
		&& (event.deviceType == eIDT_Keyboard
			|| (event.deviceType == eIDT_Mouse && (event.keyId == eKI_MouseWheelUp || event.keyId == eKI_MouseWheelDown))))
		Navigate(event.keyId);
	return event.deviceType == eIDT_Keyboard || event.deviceType == eIDT_Mouse || event.deviceType == eIDT_Gamepad;
}

bool CPerformanceDebug::Navigate(EKeyId key)
{
	if (key == eKI_Escape)
	{
		SetOpen(false);
		return true;
	}
	BuildRows();
	if (m_rows.empty())
		return false;
	m_scrolling = false; // Code Modification - Menu Motion: a key or the wheel takes over from the animated scroll
	switch (key)
	{
	case eKI_MouseWheelUp:
	case eKI_Up: m_focus = max(0, m_focus - 1); break;
	case eKI_MouseWheelDown:
	case eKI_Down: m_focus = min(int(m_rows.size()) - 1, m_focus + 1); break;
	// Code Modification - Menu Feedback: the keys press the same arrows as the mouse.
	case eKI_Left: MarkPress(m_focus, -1); Adjust(m_rows[m_focus], -1); break;
	case eKI_Right: MarkPress(m_focus, 1); Adjust(m_rows[m_focus], 1); break;
	// End of Code Modification - Menu Feedback
	case eKI_Enter: Adjust(m_rows[m_focus], 0); break;
	default: return false;
	}
	KeepFocusVisible();
	return true;
}

// Code Modification - Menu Layout: Budget space for category headers so the list fills the viewport.
bool CPerformanceDebug::StartsSection(int row, int first) const
{
	return row == first || std::strcmp(m_rows[row - 1].section, m_rows[row].section) != 0;
}

int CPerformanceDebug::VisibleEnd(int first) const
{
	float y = listTop;
	int row = first;
	for (; row < int(m_rows.size()); ++row)
	{
		y += rowHeight + (StartsSection(row, first) ? sectionHeight : 0.f);
		if (y > listBottom)
			break;
	}
	return row;
}

void CPerformanceDebug::KeepFocusVisible()
{
	if (m_rows.empty())
	{
		m_firstVisible = 0;
		return;
	}

	// Keep overlapping rows while scrolling. Backfill after the list shrinks or reaches its end.
	const int count = int(m_rows.size());
	const int before = m_firstVisible; // Code Modification - Menu Motion
	m_firstVisible = clamp_tpl(m_firstVisible, 0, m_focus);
	while (m_focus >= VisibleEnd(m_firstVisible))
		++m_firstVisible;
	// Code Modification - Menu Motion: A pinned category keeps the space under the list end until the view moves for another reason.
	const bool pinned = m_pinned;
	if (m_firstVisible != before)
		m_pinned = m_scrolling = false;
	if (!m_pinned && VisibleEnd(m_firstVisible) == count)
		while (m_firstVisible > 0 && VisibleEnd(m_firstVisible - 1) == count)
			--m_firstVisible;
	// Leaving a pinned view refills the empty space, which can move the list by many rows: glide there instead of jumping.
	if (pinned && !m_pinned && m_firstVisible != before && gEnv->pTimer)
	{
		m_scrollFrom = m_drawnOffset;
		m_thumbFrom = m_drawnThumb;
		m_thumbHeightFrom = m_drawnThumbHeight;
		m_scrollStart = gEnv->pTimer->GetAsyncCurTime();
		m_scrolling = true;
	}
	// End of Code Modification - Menu Motion
}
// End of Code Modification - Menu Layout

void CPerformanceDebug::BuildRows()
{
	const char* focus = m_focus < int(m_rows.size()) ? m_rows[m_focus].label : nullptr;
	// Code Modification - Menu Row Levels: Two groups may share a child name ("Radius (m)"), so the level picks the right one.
	const int focusLevel = m_focus < int(m_rows.size()) ? m_rows[m_focus].level : 0;
	// End of Code Modification - Menu Row Levels
	m_rows.clear();
	const auto add = [this](const char* section, const char* label, const char* name, float low, float high,
		float step = 1, const char* const* names = nullptr)
	{
		if (Editable(name))
			m_rows.push_back({section, label, Action::Variable, name, low, high, step, names});
	};
	if (std::all_of(std::begin(groups), std::end(groups), Editable))
		m_rows.push_back({"Display", "Overall graphics quality", Action::Preset});
	add("Display", "VSync", "r_VSync", 0, 1, 1, toggle);
	if (Editable("sys_MaxFPS"))
		m_rows.push_back({"Display", "FPS cap", Action::FrameCap, "sys_MaxFPS"});
	if (m_panel)
		add("Display", "Menu size (%)", "pd_ui_scale", 75, 150, 5); // Code Modification - Scaleform Panel
	// Code Modification - GI Debug Rows
	const auto choose = [this](const char* section, const char* label, const char* name, const ChoiceEntry* entries, int count)
	{
		if (!Editable(name))
			return;
		Row row{section, label, Action::Choice, name};
		row.choices = entries;
		row.choiceCount = count;
		m_rows.push_back(row);
	};
	// End of Code Modification - GI Debug Rows

	// Code Modification - DLSS Upscaler: One section owns the upscaler, the input resolution and AA. With DLSS on, DLSS is the
	// AA and the upscaler, so the native scale and AA rows are hidden; turning DLSS off restores and shows them again.
	const char* upscaling = "Upscaling / anti-aliasing";
	const bool dlss = DLSSEnabled();
	if (DLSSAvailable() && Editable("r_DLSS_Enable"))
		m_rows.push_back({upscaling, "Upscaler", Action::Upscaler, "r_DLSS_Enable"});
	if (dlss)
	{
		if (Editable("r_DLSS_QualityPreset"))
			m_rows.push_back({upscaling, "DLSS quality", Action::DLSSQuality, "r_DLSS_QualityPreset"});
		if (ReadInt("r_DLSS_QualityPreset") == 0)
			add(upscaling, "DLSS input scale (%)", "r_DLSS_ScalePercent", 35, 100, 5);
		if (Editable("r_DLSS_Model"))
			m_rows.push_back({upscaling, "DLSS model", Action::DLSSModel, "r_DLSS_Model"});
		m_rows.push_back({upscaling, "DLSS input", Action::DLSSInfo});
		// Code Modification - DLSS Reflex and Frame Generation: Without the boot-time frame generation plugin a short note says
		// how to get it instead of a selector that cannot work. Frame generation forces Reflex on, so the Reflex selector is
		// replaced by a note while it runs.
		const bool frameGenerationAvailable = FrameGenerationAvailable() && Editable("r_DLSS_FG");
		const bool frameGeneration = frameGenerationAvailable && ReadInt("r_DLSS_FG") != 0;
		if (frameGenerationAvailable)
		{
			m_rows.push_back({upscaling, "Frame generation", Action::FrameGeneration, "r_DLSS_FG"});
			if (ReadInt("r_DLSS_FG") == -1)
				add(upscaling, "FG target FPS (0 = refresh)", "r_DLSS_FG_TargetFPS", 0, 360, 10);
		}
		else if (CVar("r_DLSS_FG"))
			m_rows.push_back({upscaling, "Frame generation", Action::FrameGenerationNote});
		if (frameGeneration)
			m_rows.push_back({upscaling, "NVIDIA Reflex", Action::ReflexNote});
		else
		{
			add(upscaling, "NVIDIA Reflex", "r_DLSS_Reflex", 0, 2, 1, reflexModes);
			if (ReadInt("r_DLSS_Reflex") > 0)
				add(upscaling, "Reflex FPS limit (0 = no cap)", "r_DLSS_ReflexFPSLimit", 0, 360, 10);
		}
		// End of Code Modification - DLSS Reflex and Frame Generation
	}
	else
	{
		const bool scale = Editable("r_CustomResWidth") && Editable("r_CustomResHeight") && ReadInt("r_Supersampling", 1) <= 1;
		if (scale)
			m_rows.push_back({upscaling, "Internal scale", Action::Scale});
		add(upscaling, "Anti-aliasing", "r_AntialiasingMode", 0, 4, 1, aa);
	}
	// End of Code Modification - DLSS Upscaler

	auto* time = m_level ? TimeOfDay() : nullptr;
	const bool hasLighting = time && CVar("e_svoTI_IntegrationMode") && gEnv->pRenderer->GetISvoRenderer();
	const auto lighting = hasLighting ? ReadLighting(*time) : Lighting{};
	const auto backend = gEnv->pRenderer->GetRenderType();
	const bool dx11 = backend == ERenderType::Direct3D11;
	const bool dx12 = backend == ERenderType::Direct3D12;
	// Code Modification - Session GI Selectors: Gate each system's rows on the effective selection. The probe host runs on
	// DX11 and DX12, and hosts Probe GI, Split Radiance Cascades and Surfel GI; only the active system shows its rows.
	const int diffuseMode = EffectiveDiffuseMode(lighting);
	const Probe probeMethod = EffectiveProbeMethod(lighting);
	const Reflection reflectionMethod = EffectiveReflections(lighting);
	const bool probeSelected = ITimeOfDay::UsesProbeGIHost(diffuseMode);
	const bool hostActive = hasLighting && probeSelected && (dx11 || dx12) && SvoApplied() && CVar("e_ti_ProbeGI_Enable");
	const bool probeActive = hostActive && diffuseMode == int(Diffuse::ProbeGI);
	const bool probeAo = hostActive && CVar("e_ti_ProbeGI_NativeAO");
	// End of Code Modification - Session GI Selectors
	if (hasLighting)
	{
		// Code Modification - Session GI Selectors: Prefer the session selector; older engine DLLs keep the level row.
		if (Editable("r_GI"))
			m_rows.push_back({"Global illumination", "GI system", Action::SessionGI, "r_GI"});
		else
			m_rows.push_back({"Global illumination", "Integration mode", Action::DiffuseGI});
		// Code Modification - GI Off and Reflection Denoiser: With GI Off the 3D engine drives e_svoTI_Apply from the reflection choice,
		// so the shared switch would be overwritten every frame; it is hidden instead.
		if (!GIOff())
			add("Global illumination", "Total Illumination (shared)", "e_svoTI_Apply", 0, 1, 1, toggle);
		// End of Code Modification - GI Off and Reflection Denoiser
		// Code Modification - Voxel GI Rows: SVOGI Basic and Advanced read these level values every frame.
		if (!probeSelected && !GIOff())
			for (const VoxelEntry& entry : voxelEntries)
			{
				// Code Modification - SVOGI Bounces: SVOGI Basic (e_svoTI_IntegrationMode 0) clamps e_svoTI_NumberOfBounces to at most
				// one bounce (C3DEngine::UpdateTISettings), so the row would change nothing there. Advanced keeps it.
				if (entry.integer == &ITimeOfDay::TotalIllumAdv::numberOfBounces && diffuseMode == int(Diffuse::Basic))
					continue;
				// End of Code Modification - SVOGI Bounces
				Row row{"Global illumination", entry.label, Action::Voxel};
				row.low = entry.low;
				row.high = entry.high;
				row.step = entry.step;
				row.voxel = &entry;
				m_rows.push_back(row);
			}
		// End of Code Modification - Voxel GI Rows
		if (hostActive && diffuseMode == int(Diffuse::SplitRadianceCascades))
		{
			const char* src = "Global illumination"; // Code Modification - GI Category: every GI method stays under one header
			add(src, "Bounce intensity", "e_ti_ProbeGI_LightScale", 0, 8, .05f);
			add(src, "Cascades", "e_ti_SRC_Cascades", 2, 5);
			add(src, "Probe spacing (m)", "e_ti_SRC_ProbeSpacing", .1f, 1, .05f);
			add(src, "Base directions (N x N)", "e_ti_SRC_BaseDirections", 2, 8);
			add(src, "Ray length (m)", "e_ti_SRC_MaxDistance", 10, 400, 10);
			add(src, "Ray stride (pixels)", "e_ti_SRC_RayStride", 1, 4);
			add(src, "Probe budget", "e_ti_SRC_ProbeBudget", 4096, 65536, 4096);
			add(src, "Bounce gain", "e_ti_SRC_BounceGain", 0, 1, .05f);
			add(src, "History samples", "e_ti_SRC_HistorySamples", 16, 1024, 16);
			add(src, "Debug view", "e_ti_SRC_Debug", 0, 5, 1, srcDebugModes);
			// Code Modification - GI Performance Level 4: Level 4 (coarser host grid at high resolutions, fewer rays on converged bins) is the
			// 4K level of the 3D engine; Low selects it.
			add(src, "Performance level", "e_ti_SRC_Performance", 0, 4); // Code Modification - GI Debug Rows
			// End of Code Modification - GI Performance Level 4
		}
		if (hostActive && diffuseMode == int(Diffuse::SurfelGI))
		{
			const char* surfel = "Global illumination";
			add(surfel, "Bounce intensity", "e_ti_ProbeGI_LightScale", 0, 8, .05f);
			add(surfel, "GI ray distance (m)", "e_ti_ProbeGI_RayDistance", 2, 128, 1);
			add(surfel, "Rays per frame (restarts cache)", "e_ti_SurfelGI_RayBudget", 8192, 262144, 8192);
			add(surfel, "Rays per surfel", "e_ti_SurfelGI_RaysPerSurfel", 1, 64);
			add(surfel, "In-view update interval (frames)", "e_ti_SurfelGI_InViewInterval", 1, 16);
			add(surfel, "Multiple bounces", "e_ti_SurfelGI_MultiBounce", 0, 1, 1, toggle);
			add(surfel, "Path guiding", "e_ti_SurfelGI_PathGuiding", 0, 1, 1, toggle);
			add(surfel, "Gather downsample", "e_ti_SurfelGI_Downsample", 1, 4);
			add(surfel, "Estimator", "e_ti_SurfelGI_Variant", 0, 1, 1, surfelEstimators);
			add(surfel, "Debug view", "e_ti_SurfelGI_Debug", 0, 4, 1, surfelDebugModes);
			// Code Modification - GI Debug Rows
			add(surfel, "Surfel history (updates)", "e_ti_SurfelGI_HistoryFrames", 2, 256, 2);
			add(surfel, "Surfel size (pixels)", "e_ti_SurfelGI_SurfelPixelRadius", 2, 64, 1);
			add(surfel, "Exact hit lookup", "e_ti_SurfelGI_ExactHitLookup", 0, 1, 1, toggle);
			// Code Modification - GI Performance Level 4: Level 4 (a quarter of the rays, slower in-view refresh, coarser gather) is the 4K
			// level of the 3D engine; Low selects it.
			add(surfel, "Performance level", "e_ti_SurfelGI_Performance", 0, 4);
			// End of Code Modification - GI Performance Level 4
			// End of Code Modification - GI Debug Rows
		}
		// Code Modification - GI Debug Rows
		if (hostActive && diffuseMode == int(Diffuse::WorldRadianceCascades))
		{
			const char* wrc = "Global illumination";
			choose(wrc, "Voxel debug view", "e_ti_WRC_Debug", wrcViews, CRY_ARRAY_COUNT(wrcViews));
			add(wrc, "Bounce intensity", "e_ti_ProbeGI_LightScale", 0, 8, .05f);
			add(wrc, "GI ray distance (m)", "e_ti_ProbeGI_RayDistance", 2, 128, 1);
			add(wrc, "Multiple bounces", "e_ti_WRC_MultiBounce", 0, 1, 1, toggle);
			add(wrc, "Near field contact", "e_ti_WRC_NearField", 0, 1, 1, toggle);
			add(wrc, "Probe relocation", "e_ti_WRC_ProbeRelocation", 0, 1, 1, toggle);
			add(wrc, "Emission", "e_ti_WRC_Emission", 0, 1, 1, toggle);
			add(wrc, "Performance level", "e_ti_WRC_Performance", 0, 3);
		}
		// End of Code Modification - GI Debug Rows
		// End of Code Modification - Session GI Selectors
		if (probeActive)
		{
			const bool screen = probeMethod == Probe::ScreenProbeGather;
			const bool volume = probeMethod == Probe::VolumetricProbes;
			const char* quality = "Global illumination";
			const char* debug = "Global illumination";
			// Code Modification - Session GI Selectors: The session method row replaces the level row when it exists.
			if (Editable("r_GI_ProbeMethod"))
				m_rows.push_back({"Global illumination", "Probe GI method", Action::SessionProbeMethod, "r_GI_ProbeMethod"});
			else if (HasProbeMethods())
				m_rows.push_back({"Global illumination", "Probe transport", Action::ProbeMethod});
			// End of Code Modification - Session GI Selectors
			add(quality, "Bounce intensity", "e_ti_ProbeGI_LightScale", 0, 4, .05f);
			add(quality, "GI ray distance (m)", "e_ti_ProbeGI_RayDistance", 1, 128, 1);
			if (!screen)
				add(quality, "Diffuse gather resolution", "e_ti_ProbeGI_Downsample", 1, 2, 1, gatherSizes);
			if (screen)
			{
				add(quality, "GI Screen Traces", "e_ti_ProbeGI_ScreenTraces", 0, 1, 1, toggle);
				add(quality, "Adaptive screen probes (experimental)", "e_ti_ProbeGI_AdaptiveScreenProbes", 0, 1, 1, toggle);
				// Code Modification - GI Debug Rows: The a-trous passes only run with the temporal filtering.
				if (ReadInt("e_ti_ProbeGI_ScreenProbeFiltering", 2) == 2)
					add(quality, "A-trous filter", "e_ti_ProbeGI_ScreenProbeAtrous", 0, 1, 1, toggle);
				add(quality, "Long history", "e_ti_ProbeGI_ScreenProbeLongHistory", 0, 1, 1, toggle);
				add(quality, "GI owns sky", "e_ti_ProbeGI_ScreenProbeOwnsSky", 0, 1, 1, toggle);
				add(quality, "RIS light sampling", "e_ti_ProbeGI_ScreenProbeRIS", 0, 1, 1, toggle);
				add(quality, "Near field + world probes", "e_ti_ProbeGI_ScreenProbeNearField", 0, 1, 1, toggle);
				// End of Code Modification - GI Debug Rows
			}
			if (volume)
			{
				add(quality, "Fine grid spacing (m)", "e_ti_ProbeGI_CellSize", .15f, 4, .05f);
				add(quality, "Grid cells per axis", "e_ti_ProbeGI_GridResolution", 4, 64, 1);
				add(quality, "Clipmaps", "e_ti_ProbeGI_Clipmaps", 1, 6, 1);
				add(quality, "Clipmap spacing ratio", "e_ti_ProbeGI_ClipmapSpacingRatio", 1.25f, 2, .05f);
				add(quality, "Sparse slots (0 = dense)", "e_ti_ProbeGI_SparseSlots", 0, 16384, 256);
				add(quality, "Updated probes / frame", "e_ti_ProbeGI_UpdateBudget", 1, 512, 10);
				add(quality, "Publication fade frames", "e_ti_ProbeGI_PublicationFadeFrames", 0, 16);
				add(quality, "Filter matched visibility", "e_ti_ProbeGI_FilterMatchedVisibility", 0, 1, 1, toggle);
				// Code Modification - GI Debug Rows
				add(quality, "Probe relocation", "e_ti_ProbeGI_Relocation", 0, 1, 1, toggle);
				add(quality, "Probe classification", "e_ti_ProbeGI_Classification", 0, 1, 1, toggle);
				add(quality, "Smooth weights", "e_ti_ProbeGI_SmoothWeights", 0, 1, 1, toggle);
				add(quality, "Firefly clamp", "e_ti_ProbeGI_FireflyClamp", 0, 1, 1, toggle);
				// End of Code Modification - GI Debug Rows
			}
			add(quality, "Performance level", "e_ti_ProbeGI_Performance", 0, 3); // Code Modification - GI Debug Rows
			// Code Modification - GI Debug Rows: Views are listed by name per method; a view of another method left on is turned off,
			// as the level panel does, so the row always shows the value in effect.
			const ChoiceEntry* views = screen ? screenViews : volume ? volumetricViews : surfaceViews;
			const int viewCount = int(screen ? CRY_ARRAY_COUNT(screenViews) : volume ? CRY_ARRAY_COUNT(volumetricViews) : CRY_ARRAY_COUNT(surfaceViews));
			if (Editable("e_ti_ProbeGI_DebugProbes"))
			{
				const int current = ReadInt("e_ti_ProbeGI_DebugProbes");
				if (std::none_of(views, views + viewCount, [current](const ChoiceEntry& entry) { return entry.value == current; }))
					CVar("e_ti_ProbeGI_DebugProbes")->Set(0);
			}
			choose(debug, "Debug view", "e_ti_ProbeGI_DebugProbes", views, viewCount);
			const int debugMode = ReadInt("e_ti_ProbeGI_DebugProbes");
			if (volume && debugMode == 1)
			{
				choose(debug, "Sphere color", "e_ti_ProbeGI_DebugProbeView", sphereColors, CRY_ARRAY_COUNT(sphereColors));
				if (ReadInt("e_ti_ProbeGI_DebugProbeView") == 0)
					add(debug, "Mirror spheres", "e_ti_ProbeGI_DebugProbeMirror", 0, 1, 1, toggle);
				add(debug, "Nearest cascade only", "e_ti_ProbeGI_DebugProbeNearestCascade", 0, 1, 1, toggle);
			}
			// End of Code Modification - GI Debug Rows
			if (!screen && debugMode > 0)
			{
				if (volume)
					add(debug, "Debug clipmap (-1 = all)", "e_ti_ProbeGI_DebugClipmap", -1, float(clamp_tpl(ReadInt("e_ti_ProbeGI_Clipmaps", 4), 1, 6) - 1));
				add(debug, "Probe shape", "e_ti_ProbeGI_DebugProbeShape", 0, 1, 1, debugShapes);
			}
		}

	}
	// Code Modification - Ambient Occlusion Rows: The section has the same rows in every GI mode, as in the Environment Editor's
	// Ambient Occlusion group (TimeOfDayConstants.cpp SerializeAmbientOcclusion): "RTAO" On/Off with its settings, then
	// "Screen-space AO" On/Off with its Method and settings; both can be on together (r_RTAO_ScreenDetail runs a screen-space
	// method under the rays, ScreenSpaceObscurance.cpp:101). In the GI modes with their own AO profile (Probe GI, Split Radiance
	// Cascades, Surfel GI, World Radiance Cascades: CSvoRenderer::UsesProbeGIView, D3D_SVO.cpp:5516) the same rows drive
	// e_ti_ProbeGI_NativeAO and e_ti_ProbeGI_AOMethod, which replace r_ssdo and r_ssdoMethod there
	// (ScreenSpaceObscurance.cpp:27-46); with e_ti_ProbeGI_NativeAO -1 the renderer settings apply, so the rows drive those.
	// RTAO is hidden on DX11: the ray traced method needs DX12 with the BVH (SceneTreeCVars.inl:122).
	const char* ao = "Ambient occlusion / SSDO";
	m_probeAoView = probeAo;
	const AOState aoState = ReadAO();
	if (aoState.screen)
		m_aoScreenMethod = aoState.screenMethod;
	// Code Modification - Menu Row Levels: Marks every row added since 'first' as a setting of the given level.
	const auto nest = [this](size_t first, int level)
	{
		for (size_t i = first; i < m_rows.size(); ++i)
			m_rows[i].level = level;
	};
	// End of Code Modification - Menu Row Levels
	if (dx12 && Editable(aoState.method))
	{
		m_rows.push_back({ao, "RTAO", Action::AOToggle, aoState.method, 0});
		m_rows.back().parent = true; // Code Modification - Menu Row Levels
	}
	if (dx12 && aoState.ray)
	{
		// Code Modification - Menu Row Levels: The RTAO settings drop their "RTAO" prefix; the guide line under RTAO names the group.
		const size_t rtaoSettings = m_rows.size();
		add(ao, "Radius (m)", aoState.probeProfile ? "e_ti_ProbeGI_AORadius" : "r_RTAO_Radius", .25f, 250, .25f);
		add(ao, "Power", "r_RTAO_Power", .1f, 4, .1f);
		add(ao, "Bias (m)", "r_RTAO_Bias", 0, .5f, .005f);
		add(ao, "Max distance (m, 0 = reach)", "r_RTAO_MaxDistance", 0, 500, 10);
		add(ao, "Falloff at max distance", "r_RTAO_MaxDistanceFade", .01f, 1, .01f);
		add(ao, "Quality", "r_RTAO_Quality", 0, 2, 1, rtaoQuality);
		add(ao, "Rays per pixel", "r_RTAO_RaysPerPixel", 1, 4);
		add(ao, "Temporal frames", "r_RTAO_TemporalFrames", 1, 64);
		// Code Modification - RTAO Far Radius Step: One meter per press, so the short far radii stay reachable.
		add(ao, "Far radius (m)", "r_RTAO_FarRadius", 0, 250, 1);
		// End of Code Modification - RTAO Far Radius Step
		// End of Code Modification - Menu Row Levels
		// A screen-space method under the rays brings its own normal map detail and covers the pixels beyond the reach, so
		// these rows act on the rays alone (as in the Environment Editor).
		if (!aoState.screen)
		{
			add(ao, "Normal map detail", "r_RTAO_NormalDetail", 0, 1, 1, toggle);
			if (ReadInt("r_RTAO_NormalDetail") > 0)
				add(ao, "Normal map detail strength", "r_RTAO_NormalDetailStrength", 0, 4, .1f);
			add(ao, "Far fallback", "r_RTAO_FarFallback", 0, 1, 1, toggle);
		}
		nest(rtaoSettings, 1); // Code Modification - Menu Row Levels
	}
	if (Editable(aoState.enabled) && Editable(aoState.method))
	{
		m_rows.push_back({ao, "Screen-space AO", Action::AOToggle, aoState.enabled, 1});
		m_rows.back().parent = true; // Code Modification - Menu Row Levels
	}
	if (aoState.screen)
	{
		m_rows.push_back({ao, "Method", Action::AOMethod, aoState.method});
		// Code Modification - Menu Row Levels: Method belongs to Screen-space AO; its settings belong to Method.
		m_rows.back().level = 1;
		const size_t methodSettings = m_rows.size();
		// End of Code Modification - Menu Row Levels
		// The profile radius is the ray length while the rays run, so it is listed with the RTAO rows then.
		if (!aoState.probeProfile || !aoState.ray || !dx12)
			add(ao, "Radius (m)", aoState.probeProfile ? "e_ti_ProbeGI_AORadius" : (aoState.screenMethod == 0 ? "r_ssdoRadius" : "r_ssdoGTRadius"),
				.05f, 5, .05f);
		if (aoState.screenMethod == 1 || aoState.screenMethod == 2)
			add(ao, "Min screen radius", "r_ssdoGTMinScreenRadius", 0, .2f, .01f);
		if (dx12 && aoState.ray)
			add(ao, "Combined strength", "r_RTAO_CombinedStrength", 0, 1, .05f);
		nest(methodSettings, 2); // Code Modification - Menu Row Levels
	}
	if (aoState.ray || aoState.screen)
	{
		add(ao, aoState.probeProfile ? "AO indirect strength" : "AO strength", aoState.probeProfile ? "e_ti_ProbeGI_AOStrength" : "r_ssdoAmountAmbient",
			0, 4, .05f);
		add(ao, "AO debug view", "r_ssdoDebug", 0, 1, 1, toggle); // Code Modification - GI Debug Rows
		if (dx12 && aoState.ray)
			choose(ao, "RTAO debug buffer", "r_RTAO_Debug", rtaoViews, CRY_ARRAY_COUNT(rtaoViews));
	}
	// End of Code Modification - Ambient Occlusion Rows

	if (hasLighting)
	{
		const char* reflections = "Reflections";
		// Code Modification - Session GI Selectors: r_GI_Reflections is a session choice; without it the level row remains.
		if (Editable("r_GI_Reflections"))
			m_rows.push_back({reflections, "Reflection method", Action::SessionReflections, "r_GI_Reflections"});
		else
			m_rows.push_back({reflections, "Reflection method", Action::ReflectionMethod});
		// End of Code Modification - Session GI Selectors
		const auto rtSettings = ReflectionSettings(reflectionPresets[0]);
		if (Editable("r_SSReflections"))
			m_rows.push_back({reflections, "Screen-space reflections", Action::SSR});
		if (SvoApplied() && (!probeSelected || reflectionMethod != Reflection::Default))
		{
			if (Editable("e_svoTI_SSDepthTrace"))
				m_rows.push_back({reflections, "Reflection Depth Trace", Action::Depth});
			if (lighting.ssDepthTrace > 0 && HasProbeMethods())
				add(reflections, "Depth Trace can suppress SSR", "e_svoTI_SSDepthTraceDisablesSSReflections", 0, 1, 1, toggle);
		}
		if (reflectionMethod == Reflection::Voxel && SvoApplied() && CVar("e_svoTI_VoxelReflectionCloudShadows"))
			m_rows.push_back({reflections, "Voxel reflection cloud shadows", Action::CloudShadows});

		if (reflectionMethod == Reflection::RayTracing && SvoApplied() && (dx11 || dx12))
		{
			const char* rt = "Ray-traced reflections";
			choose(rt, "RT debug view", "r_RT_Reflections_Debug", rtViews, CRY_ARRAY_COUNT(rtViews)); // Code Modification - GI Debug Rows
			if (std::all_of(rtSettings.begin(), rtSettings.end(), [](const Setting& setting) { return Editable(setting.name); }))
				m_rows.push_back({rt, "RT quality preset", Action::ReflectionPreset});
			// Code Modification - Character Reflections: This switch is independent of RT quality.
			add(rt, "Characters in reflections", "r_RT_Reflections_DynamicGeometry", 0, 1, 1, toggle);
			if (dx12)
				add(rt, "Requested RT backend", "r_RT_Reflections_Backend", 0, 1, 1, rtBackend);
			add(rt, "Reflection ray distance (m)", "r_RT_Reflections_MaxRayDistance", 1, 128);
			add(rt, "Reflection camera distance (m)", "r_RT_Reflections_MaxCameraDistance", 1, 256);
			if (Editable("r_RT_Reflections_HitSpecular"))
				m_rows.push_back({rt, "Additional mirror bounces", Action::SpecularBounces, "r_RT_Reflections_HitSpecular"});
			add(rt, "Environment at unresolved hits", "r_RT_Reflections_HitEnvironmentFallback", 0, 1, 1, toggle);
			// Probe GI supplies its own RT hit path. The legacy voxel parameter blends misses;
			// the independent path treats any positive value as enabling the voxel base.
			if (!probeActive)
			{
				if (lighting.preserveLegacyReflectionComposition)
					add(rt, "Voxel fallback blend", "r_RT_Reflections_VoxelFallback", 0, 1, .1f);
				else
					add(rt, "Voxel base beyond RT coverage", "r_RT_Reflections_VoxelFallback", 0, 1, 1, toggle);
			}
			add(rt, "Minimum smoothness", "r_RT_Reflections_MinSmoothness", 0, 1, .05f);
			add(rt, "Reflection trace scale", "r_RT_Reflections_ResolutionScale", .25f, 1, .05f);
			if (ReadReflectionStatus().backend == ISvoRenderer::EReflectionBackend::Software)
				add(rt, "Software samples", "r_RT_Reflections_Samples", 1, 4);
			add(rt, "Reflection denoiser", "r_RT_Reflections_Denoiser", 0, 3, 1, denoisers); // Code Modification - GI Off and Reflection Denoiser: 3 = NRD.
			const bool denoised = ReadInt("r_RT_Reflections_Denoiser") != 0;
			const auto* resolution = CVar("r_RT_Reflections_ResolutionScale");
			const bool reduced = resolution && resolution->GetFVal() < 1;
			if (denoised && (!reduced || ReadInt("r_RT_Reflections_Upscale")))
				add(rt, "Denoiser strength", "r_RT_Reflections_DenoiserStrength", 0, 3, .05f);
			if (denoised && reduced)
				add(rt, "Reflection upscale", "r_RT_Reflections_Upscale", 0, 1, 1, toggle);
			add(rt, "Roughness ray reduction", "r_RT_Reflections_RoughnessTraceReduction", 0, 1, .05f);
			if (denoised)
				add(rt, "Rough reflection blur", "r_RT_Reflections_RoughBlur", 0, 2, .05f);
			add(rt, "Reflection contact blur", "r_RT_Reflections_ContactBlur", 0, 1, .05f);
			add(rt, "Mirror contact blur", "r_RT_Reflections_MirrorContactBlur", 0, 1, .05f);
			if (CVar("r_RT_Reflections_MirrorContactBlur") && CVar("r_RT_Reflections_MirrorContactBlur")->GetFVal() > 0)
				add(rt, "Mirror blur height (m)", "r_RT_Reflections_MirrorContactBlurHeight", 0, 8, .25f);
		}
	}
	if (!hasLighting && Editable("r_SSReflections"))
		add("Reflections", "Screen-space reflections", "r_SSReflections", 0, 1, 1, toggle);
	add("Graphics quality details", "Object detail", groups[0], 1, 4, 1, groupNames);
	add("Graphics quality details", "Shadows", groups[1], 1, 4, 1, groupNames);
	add("Graphics quality details", "Textures", groups[2], 1, 4, 1, groupNames);
	add("Graphics quality details", "Particles", groups[3], 1, 4, 1, groupNames);
	m_rows.push_back({"Session", "Restore settings changed by this menu", Action::Restore});

	// Code Modification - Menu Row Levels
	const auto found = std::find_if(m_rows.begin(), m_rows.end(), [focus, focusLevel](const Row& row)
	{
		return focus && std::strcmp(focus, row.label) == 0 && row.level == focusLevel;
	});
	// End of Code Modification - Menu Row Levels
	m_focus = found == m_rows.end() ? clamp_tpl(m_focus, 0, int(m_rows.size()) - 1) : int(found - m_rows.begin());
	KeepFocusVisible();
}

string CPerformanceDebug::Value(const Row& row) const
{
	// Code Modification - Voxel GI Rows
	if (row.action == Action::Voxel)
	{
		const float value = ReadVoxel(*row.voxel);
		if (row.voxel->flag)
			return value > 0.f ? "On" : "Off";
		return string().Format(row.step < 1 ? "%.2f" : "%.0f", value);
	}
	// End of Code Modification - Voxel GI Rows
	// Code Modification - Ambient Occlusion Rows
	if (row.action == Action::AOToggle)
	{
		const AOState state = ReadAO();
		return (row.low == 0 ? state.ray : state.screen) ? "On" : "Off";
	}
	if (row.action == Action::AOMethod)
		return aoModes[clamp_tpl(ReadAO().screenMethod, 0, 3)];
	// End of Code Modification - Ambient Occlusion Rows
	// Code Modification - GI Debug Rows
	if (row.action == Action::Choice)
	{
		const int value = ReadInt(row.cvar);
		for (int i = 0; i < row.choiceCount; ++i)
			if (row.choices[i].value == value)
				return row.choices[i].label;
		return string().Format("Console value %d", value);
	}
	// End of Code Modification - GI Debug Rows
	if (row.action == Action::SpecularBounces)
	{
		const float value = CVar(row.cvar)->GetFVal();
		if (value > 0.f && value < 1.f)
			return string().Format("%.0f%% first-bounce blend", value * 100.f);
		return string().Format("%d extra", int(clamp_tpl(value, 0.f, 5.f)));
	}
	if (row.action == Action::Variable)
	{
		const auto* var = CVar(row.cvar);
		const bool group = std::strncmp(row.cvar, "sys_spec_", 9) == 0;
		float value = group ? float(var->GetRealIVal()) : var->GetFVal();
		// Code Modification - Preset Group Detection: A detail group reads its set level when the members hold what the group
		// and that level's preset write, instead of the native comparison with the .cfg alone.
		if (group && std::any_of(std::begin(groups), std::end(groups), [&](const char* name) { return std::strcmp(name, row.cvar) == 0; }))
		{
			const int match = GroupLevelMatches(row.cvar, var->GetIVal(), m_graphicsBaseline, m_hasGraphicsBaseline);
			if (match >= 0)
				value = match > 0 ? float(var->GetIVal()) : -1.f;
		}
		// End of Code Modification - Preset Group Detection
		if (std::strcmp(row.cvar, "r_RT_Reflections_VoxelFallback") == 0 && row.names)
			return value > 0.f ? "On" : "Off";
		if (row.names && value >= row.low && value <= row.high)
			return row.names[int(value - row.low)];
		if (group && value < 0)
			return "Custom";
		return string().Format(row.step < 1 ? "%.2f" : "%.0f", value);
	}
	if (row.action == Action::Preset)
	{
		const int actual = MatchedPreset(m_graphicsBaseline, m_hasGraphicsBaseline);
		if (actual >= 0)
			return presets[actual].name;
		return m_presetChoice < 0 ? "Custom" : string().Format("Custom | Last preset: %s", presets[m_presetChoice].name);
	}
	if (row.action == Action::ReflectionPreset)
	{
		const int actual = MatchedReflectionPreset();
		return actual < 0 ? "Custom" : reflectionPresets[actual].name;
	}
	if (row.action == Action::FrameCap)
	{
		const int fps = ReadInt(row.cvar);
		return fps <= 0 ? "Unlimited" : string().Format("%d FPS", fps);
	}
	if (row.action == Action::Scale)
	{
		const int scale = ScalePercent();
		// Code Modification - Internal Render Scale: Report a renderer clamp or a pending resize.
		const auto& renderer = *gEnv->pRenderer;
		if (scale < 0)
			return "Custom dimensions";
		if (std::abs(renderer.GetWidth() * 100.f - renderer.GetOverlayWidth() * scale) > renderer.GetOverlayWidth())
			return string().Format("%d%% requested", scale);
		return string().Format("%d%%", scale);
		// End of Code Modification - Internal Render Scale
	}
	if (row.action == Action::Restore)
		return m_saved.empty() && !m_savedLighting ? "No changes" : "Enter to restore";
	// Code Modification - DLSS Upscaler: The info row reads the input size the renderer actually published.
	if (row.action == Action::Upscaler)
		return upscalers[DLSSEnabled() ? 1 : 0];
	if (row.action == Action::DLSSQuality)
		return dlssQualities[clamp_tpl(ReadInt(row.cvar), 0, 5)];
	if (row.action == Action::DLSSModel)
	{
		const int model = ReadInt(row.cvar);
		return model == 3 ? "DLSS 3 (CNN)" : model == 4 ? "DLSS 4.5 (transformer)" : "Runtime default";
	}
	if (row.action == Action::DLSSInfo)
	{
		const int width = ReadInt("r_DLSS_RenderWidth");
		const int height = ReadInt("r_DLSS_RenderHeight");
		return width > 0 && height > 0 ? string().Format("%d x %d input | AA by DLSS", width, height) : string("Pending renderer readback");
	}
	// End of Code Modification - DLSS Upscaler
	// Code Modification - DLSS Reflex and Frame Generation
	if (row.action == Action::FrameGeneration)
	{
		const int value = ReadInt(row.cvar);
		return value == -1 ? string("Dynamic") : value >= 2 ? string().Format("%dx", value) : string("Off");
	}
	if (row.action == Action::FrameGenerationNote)
		return "Start with r_DLSS_FG != 0 (DX12)";
	if (row.action == Action::ReflexNote)
		return "Forced on by frame generation";
	// End of Code Modification - DLSS Reflex and Frame Generation

	const auto lighting = ReadLighting(*TimeOfDay());
	// Code Modification - Session GI Selectors: -1 shows the level value that the session currently inherits.
	if (row.action == Action::SessionGI)
	{
		// Code Modification - Session GI Renumbering: Names come from the saved enum the console value maps to; a level with Total
		// Illumination Active cleared shows as Off, and Off is the requested state, not an inactive GI system.
		const int session = SessionDiffuseMode(ReadInt(row.cvar, -1));
		const int mode = session >= 0 ? session : LevelDiffuseMode(lighting);
		const string name = session < 0 ? string().Format("Level: %s", GISystemName(mode)) : string(GISystemName(mode));
		return SvoApplied() || mode == int(Diffuse::Off) ? name : name + " | Inactive";
		// End of Code Modification - Session GI Renumbering
	}
	if (row.action == Action::SessionProbeMethod)
	{
		const int value = ReadInt(row.cvar, -1);
		const int level = int(lighting.probeMethod);
		const char* levelName = level >= 0 && level < int(CRY_ARRAY_COUNT(methods)) ? methods[level] : "Unknown";
		return value < 0 ? string().Format("Level: %s", levelName) : string(value < int(CRY_ARRAY_COUNT(methods)) ? methods[value] : "Unknown");
	}
	if (row.action == Action::SessionReflections)
	{
		const int value = ReadInt(row.cvar, -1);
		// Code Modification - Session GI Renumbering: Off (r_GI_Reflections 0 or saved in the level) has no method name of its own;
		// with GI Off the level's Voxel is replaced by Default.
		if (value == giReflectionsOffSelection)
			return "Off (probes, SSR, planar only)";
		if (value < 0 && lighting.reflections == Reflection::Off)
			return "Level: Off (probes, SSR, planar only)";
		const Reflection effective = EffectiveReflections(lighting);
		if (value < 0 && GIOff() && lighting.reflections == Reflection::Voxel)
			return "Level: Voxel -> Default (GI Off)";
		// End of Code Modification - Session GI Renumbering
		string name = unsigned(effective) < CRY_ARRAY_COUNT(reflectionNames) ? reflectionNames[int(effective)] : "Unknown";
		if (effective == Reflection::RayTracing)
			name.Format("Ray Tracing | %s", ReflectionBackend());
		else if (effective == Reflection::Voxel && !SvoApplied())
			name = "Voxel | Inactive";
		return value < 0 ? "Level: " + name : name;
	}
	// End of Code Modification - Session GI Selectors
	switch (row.action)
	{
	case Action::DiffuseGI:
		return SvoApplied() ? diffuseNames[DiffuseSelection(lighting)]
			: string().Format("%s | Inactive", diffuseNames[DiffuseSelection(lighting)]);
	case Action::ReflectionMethod:
		if (lighting.reflections == Reflection::RayTracing)
			return string().Format("Ray Tracing | %s", ReflectionBackend());
		if (lighting.reflections == Reflection::Voxel && !SvoApplied())
			return "Voxel | Inactive";
		return unsigned(lighting.reflections) < CRY_ARRAY_COUNT(reflectionNames) ? reflectionNames[int(lighting.reflections)] : "Unknown";
	case Action::ProbeMethod: return uint8(lighting.probeMethod) < CRY_ARRAY_COUNT(methods) ? methods[int(lighting.probeMethod)] : "Unknown";
	case Action::SSR:
		if (lighting.ssr && !ReadInt("r_SSReflections"))
			return "Requested on | Effective off";
		return ReadInt("r_SSReflections") ? "On" : "Off";
	case Action::Depth:
	{
		const auto status = ReadReflectionStatus();
		const auto* var = CVar("e_svoTI_SSDepthTrace");
		// Code Modification - Reflection Method Defaults: A zero request takes precedence over the previous frame's status.
		const float depth = var->GetFVal();
		// Code Modification - Session GI Selectors: Compare against the effective method, which r_GI_Reflections may override.
		const bool active = status.method == uint8(EffectiveReflections(lighting)) && status.depthTrace == ISvoRenderer::EDepthTraceState::Active;
		return string().Format("%.2f | %s", depth, depth <= 0.f ? "Off" : active ? "Active" : "Pending / unavailable");
	}
	case Action::CloudShadows: return cloudModes[clamp_tpl(lighting.voxelReflectionCloudShadows, -1, 1) + 1];
	default: return {};
	}
}

void CPerformanceDebug::CaptureVariable(const char* name, bool group)
{
	const auto* var = CVar(name);
	if (!var)
		return;
	const auto tracked = [name](const SavedVariable& saved) { return std::strcmp(name, saved.name) == 0; };
	if (std::none_of(m_saved.begin(), m_saved.end(), tracked))
		m_saved.push_back({name, var->GetString(), group});
}

void CPerformanceDebug::SetVariable(const char* name, float value, bool group)
{
	auto* var = CVar(name);
	if (!Editable(name))
		return;

	CaptureVariable(name, group);
	if (group)
	{
		// Restore the parent group before restoring the original console overrides.
		const auto capture = [this](const auto& keys)
		{
			for (const char* key : keys)
				CaptureVariable(key);
		};
		if (std::strcmp(name, groups[0]) == 0)
			capture(groupObjectDetail);
		else if (std::strcmp(name, groups[1]) == 0)
			capture(groupShadows);
		else if (std::strcmp(name, groups[2]) == 0)
			capture(groupTexture);
		else if (std::strcmp(name, groups[3]) == 0)
			capture(groupParticles);
		// Code Modification - Low Preset Full Spec: The member groups come first in groupFull, so Restore gives them back before
		// their CVars.
		else if (std::strcmp(name, fullSpecGroup) == 0)
			capture(groupFull);
		// End of Code Modification - Low Preset Full Spec
	}
	if (var->GetType() == ECVarType::Int)
		var->Set(int(std::lround(value)));
	else
		var->Set(value);
}

// Code Modification - Low Preset Full Spec: Leaving Low or Medium for High or Very High gives sys_spec_Full and its member groups
// their values from before the first full-spec preset, so High and Very High start from the player's configuration and move only
// their four groups, as before Low existed.
void CPerformanceDebug::RestoreFullSpecGroups()
{
	const auto restore = [this](const char* name)
	{
		const auto saved = std::find_if(m_saved.begin(), m_saved.end(), [name](const SavedVariable& value) { return std::strcmp(value.name, name) == 0; });
		if (saved != m_saved.end() && Editable(name) && std::strcmp(CVar(name)->GetString(), saved->value.c_str()) != 0)
			CVar(name)->SetFromString(saved->value.c_str());
	};
	if (std::none_of(m_saved.begin(), m_saved.end(), [](const SavedVariable& value) { return std::strcmp(value.name, fullSpecGroup) == 0; }))
		return;
	restore(fullSpecGroup);
	for (size_t member = 0; member < groupFullMemberCount; ++member)
		restore(groupFull[member]);
}
// End of Code Modification - Low Preset Full Spec

void CPerformanceDebug::ApplyScale(int percent)
{
	const int width = gEnv->pRenderer->GetOverlayWidth();
	const int height = gEnv->pRenderer->GetOverlayHeight();
	if (width <= 0 || height <= 0)
		return;
	// Code Modification - Internal Render Scale: Request the optional renderer range only outside legacy limits.
	if (Editable("r_CustomResExtendedRange"))
		SetVariable("r_CustomResExtendedRange", percent < 50 || percent > 100 ? 1.f : 0.f);
	// End of Code Modification - Internal Render Scale
	SetVariable("r_CustomResWidth", percent == 100 ? 0.f : float(std::lround(width * percent / 100.f)));
	SetVariable("r_CustomResHeight", percent == 100 ? 0.f : float(std::lround(height * percent / 100.f)));
}

// Code Modification - DLSS Upscaler: DLSS is the AA and the upscaler while it is on, so native AA is switched off and the
// custom resolution cleared; both are remembered and reapplied when the player returns to the native path.
void CPerformanceDebug::SetUpscaler(bool dlss)
{
	if (dlss)
	{
		if (!m_hasNativeUpscale)
		{
			m_nativeAntialiasing = ReadInt("r_AntialiasingMode");
			m_nativeWidth = ReadInt("r_CustomResWidth");
			m_nativeHeight = ReadInt("r_CustomResHeight");
			m_hasNativeUpscale = true;
		}
		SetVariable("r_AntialiasingMode", 0.f);
		SetVariable("r_CustomResWidth", 0.f);
		SetVariable("r_CustomResHeight", 0.f);
		SetVariable("r_DLSS_Enable", 1.f);
		return;
	}

	SetVariable("r_DLSS_Enable", 0.f);
	if (m_hasNativeUpscale)
	{
		SetVariable("r_AntialiasingMode", float(m_nativeAntialiasing));
		SetVariable("r_CustomResWidth", float(m_nativeWidth));
		SetVariable("r_CustomResHeight", float(m_nativeHeight));
		m_hasNativeUpscale = false;
	}
}
// End of Code Modification - DLSS Upscaler

void CPerformanceDebug::SaveLighting(ITimeOfDay& time)
{
	if (m_savedLighting)
		return;
	const auto* authored = time.GetLevelIndirectLighting();
	m_hadAuthoredLighting = authored != nullptr;
	if (authored)
		m_lightingBaseline = *authored;
	m_savedLighting = true;
}

bool CPerformanceDebug::ApplyLighting(ITimeOfDay& time, const Lighting& next)
{
	const auto previous = ReadLighting(time);
	auto* depthTrace = CVar("e_svoTI_SSDepthTrace");
	const float sessionDepth = depthTrace ? depthTrace->GetFVal() : 0.f;
	SaveLighting(time);
	if (!WriteLighting(time, next))
	{
		m_message = "This level rejected the lighting settings.";
		return false;
	}
	// TimeOfDay publishes the level settings to SVOGI. Preserve the existing
	// session gate across unrelated lighting edits because Update can reapply it.
	const int application = ReadInt("e_svoTI_Apply");
	time.ConstantsChanged();
	if (auto* var = CVar("e_svoTI_Apply"))
		var->Set(application);
	if (depthTrace && next.ssDepthTrace == previous.ssDepthTrace && depthTrace->GetFVal() != sessionDepth)
		depthTrace->Set(sessionDepth);
	return true;
}

void CPerformanceDebug::Adjust(const Row& row, int direction)
{
	m_message.clear();
	// Code Modification - Live Presets: Commit each bounded step as soon as the player changes it.
	if (row.action == Action::Preset)
	{
		if (!direction)
			return;
		const int actual = MatchedPreset(m_graphicsBaseline, m_hasGraphicsBaseline);
		const int current = actual >= 0 ? actual : m_presetChoice;
		const int next = current < 0 ? 0 : clamp_tpl(current + direction, 0, int(CRY_ARRAY_COUNT(presets)) - 1);
		if (actual == next)
			return;
		m_presetChoice = next;
		// Code Modification - Graphics Preset Effects: Capture before native group callbacks and override afterward.
		if (useExtendedGraphicsPresets && !m_hasGraphicsBaseline)
		{
			for (size_t i = 0; i < m_graphicsBaseline.size(); ++i)
			{
				const char* name = graphicsEffects[i].name;
				m_graphicsBaseline[i] = ReadInt(name);
				if (Editable(name))
					CaptureVariable(name);
			}
			m_hasGraphicsBaseline = true;
		}
		const int group = presets[next].group;
		// Code Modification - Low Preset Full Spec: Low applies sys_spec_Full 1 like the reference list (the other presets their own
		// level, see Full Spec Presets; the pre-Low restore below remains only for a build without sys_spec_Full). Group callbacks may write anti-aliasing (Post Processing), which stays the player's
		// choice here, so it is put back afterwards; resolution, vsync, DX mode and DLSS are not members of any quality group.
		const int antialiasing = ReadInt("r_AntialiasingMode");
		// Code Modification - Full Spec Presets: Every preset applies its own sys_spec_Full level, never the pre-Low snapshot.
		if (FullSpecPreset(group) && Editable(fullSpecGroup))
			SetVariable(fullSpecGroup, float(group), true);
		// End of Code Modification - Full Spec Presets
		else
		{
			RestoreFullSpecGroups();
			for (const char* name : groups)
				SetVariable(name, float(group), true);
		}
		if (auto* aa = CVar("r_AntialiasingMode"))
			if (aa->GetIVal() != antialiasing && Editable("r_AntialiasingMode"))
				aa->Set(antialiasing);
		// End of Code Modification - Low Preset Full Spec
		if (useExtendedGraphicsPresets)
		{
			for (size_t i = 0; i < m_graphicsBaseline.size(); ++i)
			{
				const auto& effect = graphicsEffects[i];
				// Code Modification - Low Preset Full Spec: Low leaves these to the groups and the player.
				const int value = GraphicsEffectValue(effect, group, m_graphicsBaseline[i]);
				if (value == untouchedEffect)
					continue;
				// End of Code Modification - Low Preset Full Spec
				// Code Modification - DLSS Upscaler: Keep native AA off under DLSS; the preset value applies when DLSS is turned off.
				if (std::strcmp(effect.name, "r_AntialiasingMode") == 0 && DLSSEnabled())
				{
					if (m_hasNativeUpscale)
						m_nativeAntialiasing = value;
					continue;
				}
				// End of Code Modification - DLSS Upscaler
				SetVariable(effect.name, float(value));
			}
		}
		// End of Code Modification - Graphics Preset Effects
		return;
	}
	if (row.action == Action::ReflectionPreset)
	{
		if (!direction)
			return;
		const int actual = MatchedReflectionPreset();
		// Code Modification - Reflection Presets: Move toward higher quality on Right and allow reapplying a modified preset at either end.
		const int current = actual >= 0 ? actual : m_reflectionPresetChoice;
		const int last = int(CRY_ARRAY_COUNT(reflectionPresets)) - 1;
		const int next = current < 0 ? (direction > 0 ? 0 : last) : clamp_tpl(current + direction, 0, last);
		if (actual == next)
			return;
		m_reflectionPresetChoice = next;
		// An RT preset changes only RT CVars. The user's level and AO choices are independent.
		for (const auto& setting : ReflectionSettings(reflectionPresets[next]))
			SetVariable(setting.name, setting.value);
		return;
	}
	// End of Code Modification - Live Presets
	if (row.action == Action::Restore)
	{
		if (!direction)
			Restore();
		return;
	}
	if (!direction)
		return;
	// Code Modification - DLSS Upscaler: Each step commits immediately and stops at the ends, like the other selectors.
	if (row.action == Action::DLSSInfo)
		return;
	// Code Modification - DLSS Reflex and Frame Generation: Notes are read-only; frame generation steps through the multipliers
	// the runtime reports (r_DLSS_FrameGenMax), skips unavailable ones and stops at the ends.
	if (row.action == Action::FrameGenerationNote || row.action == Action::ReflexNote)
		return;
	if (row.action == Action::FrameGeneration)
	{
		const auto* first = std::begin(frameGenerationValues);
		const auto* last = std::end(frameGenerationValues);
		const auto* found = std::find(first, last, ReadInt(row.cvar));
		const int index = found == last ? 0 : int(found - first);
		for (int next = index + direction; next >= 0 && next < int(CRY_ARRAY_COUNT(frameGenerationValues)); next += direction)
		{
			if (FrameGenerationAllowed(frameGenerationValues[next]))
			{
				SetVariable(row.cvar, float(frameGenerationValues[next]));
				break;
			}
		}
		return;
	}
	// End of Code Modification - DLSS Reflex and Frame Generation
	if (row.action == Action::Upscaler)
	{
		const bool next = direction > 0;
		if (next != DLSSEnabled())
			SetUpscaler(next);
		return;
	}
	if (row.action == Action::DLSSQuality)
	{
		const int current = clamp_tpl(ReadInt(row.cvar), 0, 5);
		const int next = clamp_tpl(current + direction, 0, 5);
		if (next == current)
			return;
		// The custom preset without a percentage silently falls back to Quality; start it from a visible value instead.
		if (next == 0 && ReadInt("r_DLSS_ScalePercent") <= 0)
			SetVariable("r_DLSS_ScalePercent", float(dlssDefaultCustomScale));
		SetVariable(row.cvar, float(next));
		return;
	}
	if (row.action == Action::DLSSModel)
	{
		const int next = direction > 0 ? 4 : 3;
		if (next != ReadInt(row.cvar))
			SetVariable(row.cvar, float(next));
		return;
	}
	// End of Code Modification - DLSS Upscaler
	// Code Modification - Session GI Selectors: Step through the values the 3D engine accepts and stop at the ends.
	if (row.action == Action::SessionGI)
	{
		// Code Modification - Selector Start Value: Left and Right step from the system in effect, also while it comes from the
		// level; Enter goes back to following the level.
		const int current = ReadInt(row.cvar, -1);
		const int effective = SessionDiffuseMode(current) >= 0 ? current : ConsoleDiffuseValue(LevelDiffuseMode(ReadLighting(*TimeOfDay())));
		const int next = direction == 0 ? -1 : clamp_tpl(effective + direction, 0, sessionGIValues[CRY_ARRAY_COUNT(sessionGIValues) - 1]);
		if (direction == 0 ? current != -1 : next != effective)
			SetVariable(row.cvar, float(next));
		// End of Code Modification - Selector Start Value
		ApplyAdvancedBounceDefault(); // Code Modification - SVOGI Bounces
		return;
	}
	// Code Modification - Session GI Renumbering: Reflections step through Level (-1), Off (0), Default (1), Voxel (2) and Ray
	// Traced (3), skipping Voxel while GI is Off (the 3D engine would replace it by Default) and Ray Traced without an RT-capable
	// renderer.
	if (row.action == Action::SessionReflections)
	{
		const auto allowed = [](int value)
		{
			if (value == giReflectionsVoxelSelection)
				return !GIOff();
			if (value == giReflectionsRTSelection)
				return CVar("r_RT_Reflections_Backend") != nullptr;
			return true;
		};
		// Code Modification - Selector Start Value
		const int current = ReadInt(row.cvar, -1);
		if (direction == 0)
		{
			if (current != -1)
				SetVariable(row.cvar, -1.f);
			return;
		}
		int effective = current;
		if (SessionReflections(effective) < 0)
		{
			const Reflection level = ReadLighting(*TimeOfDay()).reflections;
			effective = level == Reflection::Off ? giReflectionsOffSelection : level == Reflection::RayTracing ? giReflectionsRTSelection
				: level == Reflection::Voxel && !GIOff() ? giReflectionsVoxelSelection : 1;
		}
		// End of Code Modification - Selector Start Value
		for (int next = effective + direction; next >= 0 && next <= giReflectionsRTSelection; next += direction)
		{
			if (allowed(next))
			{
				SetVariable(row.cvar, float(next));
				break;
			}
		}
		return;
	}
	// End of Code Modification - Session GI Renumbering
	if (row.action == Action::SessionProbeMethod)
	{
		// Code Modification - Selector Start Value
		const int highest = int(Probe::ScreenProbeGather);
		const int current = ReadInt(row.cvar, -1);
		const int effective = current >= 0 && current <= highest ? current
			: clamp_tpl(int(ReadLighting(*TimeOfDay()).probeMethod), 0, highest);
		const int next = direction == 0 ? -1 : clamp_tpl(effective + direction, 0, highest);
		if (direction == 0 ? current != -1 : next != effective)
			SetVariable(row.cvar, float(next));
		// End of Code Modification - Selector Start Value
		return;
	}
	// End of Code Modification - Session GI Selectors
	// Code Modification - Frame Cap: Include uncapped mode and stop at the first or last target.
	if (row.action == Action::FrameCap)
	{
		constexpr int limits[] = {30, 60, 90, 120};
		const int current = ReadInt(row.cvar);
		const auto* first = std::begin(limits);
		const auto* last = std::end(limits);
		int next = 0;
		if (direction < 0)
			next = current <= 0 ? limits[3] : *std::prev(std::lower_bound(first + 1, last, current));
		else if (current > 0)
		{
			const auto* higher = std::upper_bound(first, last, current);
			next = higher == last ? 0 : *higher;
		}
		if (next != current)
			SetVariable(row.cvar, float(next));
		return;
	}
	// End of Code Modification - Frame Cap
	if (row.action == Action::Scale)
	{
		const int scale = ScalePercent();
		// Code Modification - Internal Render Scale: Keep old renderer DLLs usable and stop at the supported limits.
		const bool extended = Editable("r_CustomResExtendedRange");
		const int minimum = extended ? 20 : 50;
		auto& renderer = *gEnv->pRenderer;
		const int longestAxis = max(renderer.GetOverlayWidth(), renderer.GetOverlayHeight());
		const int maxSize = min(renderer.GetMaxTextureSize(), ReadInt("r_CustomResMaxSize", 8192));
		const int maximum = extended && longestAxis > 0 && maxSize > 0
			? clamp_tpl(maxSize * 20 / longestAxis * 5, 100, 200) : 100;
		const int current = scale < 0 ? 100 : (scale + 2) / 5 * 5;
		const int next = clamp_tpl(current + direction * 5, minimum, maximum);
		if (next != scale)
			ApplyScale(next);
		// End of Code Modification - Internal Render Scale
		return;
	}
	// Code Modification - Voxel GI Rows
	if (row.action == Action::Voxel)
	{
		if (!direction)
			return;
		const float value = ReadVoxel(*row.voxel);
		const float next = clamp_tpl(value + direction * row.step, row.low, row.high);
		if (next != value)
			SetVoxel(*row.voxel, next);
		return;
	}
	// End of Code Modification - Voxel GI Rows
	// Code Modification - Ambient Occlusion Rows: Each switch keeps the other; Screen-space AO off keeps the method for the next on.
	if (row.action == Action::AOToggle)
	{
		const AOState state = ReadAO();
		const int remembered = m_aoScreenMethod >= 0 ? m_aoScreenMethod : state.screenMethod;
		if (state.screen)
			m_aoScreenMethod = state.screenMethod;
		// Code Modification - Clamped Menu Navigation: Like every other row, Right turns the switch on and Left turns it off; at the
		// end of the range the key does nothing instead of flipping back.
		const bool on = direction > 0;
		if (row.low == 0 && on != state.ray)
			WriteAO(on, state.screen, state.screen ? state.screenMethod : remembered);
		else if (row.low != 0 && on != state.screen)
			WriteAO(state.ray, on, remembered);
		// End of Code Modification - Clamped Menu Navigation
		return;
	}
	if (row.action == Action::AOMethod)
	{
		const AOState state = ReadAO();
		// Reference accumulates a brute force march and cannot run under the rays (no r_RTAO_ScreenDetail value for it).
		const int last = state.ray ? 2 : 3;
		const int next = clamp_tpl(state.screenMethod + direction, 0, last);
		if (next != state.screenMethod)
		{
			m_aoScreenMethod = next;
			WriteAO(state.ray, true, next);
		}
		return;
	}
	// End of Code Modification - Ambient Occlusion Rows
	// Code Modification - GI Debug Rows
	if (row.action == Action::Choice)
	{
		const int value = ReadInt(row.cvar);
		int index = 0;
		while (index < row.choiceCount && row.choices[index].value != value)
			++index;
		const int next = index == row.choiceCount ? 0 : clamp_tpl(index + direction, 0, row.choiceCount - 1);
		if (row.choices[next].value != value)
			SetVariable(row.cvar, float(row.choices[next].value));
		return;
	}
	// End of Code Modification - GI Debug Rows
	if (row.action == Action::SpecularBounces)
	{
		const float value = clamp_tpl(CVar(row.cvar)->GetFVal(), 0.f, 5.f);
		const int steps = direction > 0 ? int(std::floor(value)) + 1 : int(std::ceil(value)) - 1;
		SetVariable(row.cvar, float(clamp_tpl(steps, 0, 5)));
		return;
	}
	if (row.action == Action::Variable)
	{
		const auto* var = CVar(row.cvar);
		const bool group = std::strncmp(row.cvar, "sys_spec_", 9) == 0;
		const float value = var->GetFVal();
		const int namedValue = std::strcmp(row.cvar, "r_RT_Reflections_VoxelFallback") == 0 && row.names
			? int(value > 0.f) : int(value - row.low);
		const float next = row.names
			? row.low + clamp_tpl(namedValue + direction, 0, int(row.high - row.low))
			: clamp_tpl(value + direction * row.step, row.low, row.high);
		if (row.names ? namedValue != int(next - row.low) : next != value)
			SetVariable(row.cvar, next, group);
		return;
	}

	auto& time = *TimeOfDay();
	auto lighting = ReadLighting(time);
	switch (row.action)
	{
	case Action::DiffuseGI:
	{
		const int count = CVar("e_ti_ProbeGI_Enable") ? 3 : 2;
		const int current = DiffuseSelection(lighting);
		const int next = clamp_tpl(current + direction, 0, count - 1);
		if (next == current)
			return;
		lighting.diffuseMode = next == 2 ? int(Diffuse::ProbeGI) : next;
		lighting.preserveLegacyFullDiffuse = false;
		break;
	}
	case Action::ReflectionMethod:
	{
		const auto next = Reflection(clamp_tpl(int(lighting.reflections) + direction, 0, CVar("r_RT_Reflections_Backend") ? 2 : 1));
		if (next == lighting.reflections)
			return;
		// Code Modification - Reflection Method Defaults: Keep separate screen-space settings for Default and alternate reflections.
		const bool leavingDefault = lighting.reflections == Reflection::Default;
		const int defaultSsr = leavingDefault ? time.GetInheritedLevelIndirectLighting().ssr : m_defaultSsr;
		lighting.reflections = next;
		lighting.preserveLegacyReflectionComposition = false;
		lighting.ssDepthTrace = 0.f;
		if (next != Reflection::Default)
			lighting.ssr = 0;
		else if (defaultSsr >= 0)
			lighting.ssr = defaultSsr;
		CaptureVariable("r_SSReflections");
		CaptureVariable("e_svoTI_SSDepthTrace");
		if (ApplyLighting(time, lighting))
		{
			// Synchronize live CVars even when the authored values already matched.
			SetVariable("r_SSReflections", float(lighting.ssr));
			SetVariable("e_svoTI_SSDepthTrace", lighting.ssDepthTrace);
			m_defaultSsr = next == Reflection::Default ? -1 : defaultSsr;
		}
		return;
		// End of Code Modification - Reflection Method Defaults
	}
	case Action::ProbeMethod:
	{
		const auto next = Probe(clamp_tpl(int(lighting.probeMethod) + direction, 0, int(CRY_ARRAY_COUNT(methods)) - 1));
		if (next == lighting.probeMethod)
			return;
		lighting.probeMethod = next;
		break;
	}
	case Action::SSR:
	{
		// Update both the requested preference and current readback. The renderer may
		// still suppress general SSR when its reflection depth trace takes priority.
		const int next = direction > 0 ? 1 : 0;
		if (next == lighting.ssr && next == ReadInt("r_SSReflections"))
			return;
		lighting.ssr = next;
		SetVariable("r_SSReflections", float(next));
		break;
	}
	case Action::Depth:
	{
		auto* depthTrace = CVar("e_svoTI_SSDepthTrace");
		lighting.ssDepthTrace = clamp_tpl(depthTrace->GetFVal() + direction * .1f, 0.f, 1.4f);
		CaptureVariable("e_svoTI_SSDepthTrace");
		if (ApplyLighting(time, lighting))
			depthTrace->Set(lighting.ssDepthTrace);
		return;
	}
	case Action::CloudShadows:
	{
		const int next = clamp_tpl(lighting.voxelReflectionCloudShadows + direction, -1, 1);
		if (next == lighting.voxelReflectionCloudShadows)
			return;
		lighting.voxelReflectionCloudShadows = next;
		break;
	}
	default: return;
	}
	ApplyLighting(time, lighting);
}

void CPerformanceDebug::Restore()
{
	if (m_savedLighting && m_level)
	{
		auto& time = *TimeOfDay();
		if (!time.SetLevelIndirectLighting(m_hadAuthoredLighting ? &m_lightingBaseline : nullptr))
		{
			m_message = "The level rejected restoration.";
			return;
		}
		time.ConstantsChanged();
		m_savedLighting = false;
	}
	// Code Modification - Voxel GI Rows
	if (m_level)
		for (const auto& saved : m_savedVoxel)
			WriteVoxel(*saved.first, saved.second);
	m_savedVoxel.clear();
	m_raisedBounces = false; // Code Modification - SVOGI Bounces
	// End of Code Modification - Voxel GI Rows
	// Code Modification - Ambient Occlusion Rows: Every AO row writes through SetVariable, so the loop below gives back RTAO, its
	// settings (r_RTAO_NormalDetail and r_RTAO_FarFallback included, engine default 0), Screen-space AO and the method, in the
	// renderer and in the GI AO profile. The remembered screen-space method is menu state only and starts over too.
	m_aoScreenMethod = -1;
	// End of Code Modification - Ambient Occlusion Rows
	for (bool restoreGroups : {true, false})
		for (const auto& saved : m_saved)
			if (saved.group == restoreGroups && Editable(saved.name))
				CVar(saved.name)->SetFromString(saved.value.c_str());
	m_saved.clear();
	m_presetChoice = -1;
	// Code Modification - Graphics Preset Effects: A new preset cycle takes a fresh baseline after restoration.
	m_hasGraphicsBaseline = false;
	m_reflectionPresetChoice = -1;
	// Code Modification - DLSS Upscaler: The captured r_DLSS_Enable, AA and resolution values were restored above.
	m_hasNativeUpscale = false;
	// End of Code Modification - DLSS Upscaler
	// Code Modification - Reflection Method Defaults: Start a fresh preference cycle after restoration.
	m_defaultSsr = -1;
	m_message = "Restored captured session settings.";
}

void CPerformanceDebug::UpdateBeforeRender()
{
	if (!m_input && gEnv->pInput)
	{
		m_input = gEnv->pInput;
		m_input->AddEventListener(this);
	}
	UpdateInputCapture();
	// Code Modification - Menu Motion: After closing, only the fade-out runs, with the rows of the last open frame.
	if (!m_open && m_closing && m_panel && gEnv->pRenderer)
	{
		if (FadeValue() > 0.f)
			UpdatePanel();
		else
		{
			m_closing = false;
			HidePanel();
		}
		return;
	}
	// End of Code Modification - Menu Motion
	if (!m_open || !gEnv->pRenderer)
		return;
	BuildRows();
	// Code Modification - Scaleform Panel
	if (m_panel)
	{
		HandleMouse(); // Code Modification - Panel Mouse
		UpdatePanel();
		return;
	}
	// End of Code Modification - Scaleform Panel
	Draw();
}

// Code Modification - Scaleform Panel: The same list, values and positions as the debug geometry overlay, drawn by a SWF so the
// panel scales with the screen. The movie exists only while the menu is open.
void CPerformanceDebug::ShowPanel()
{
	if (!m_useSwf || !gEnv->pFlashUI)
		return;
	IUIElement* element = gEnv->pFlashUI->GetUIElement("PerformanceDebug");
	m_panel = element ? element->GetInstance(0) : nullptr;
	if (!m_panel)
	{
		CryLogAlways("Performance Debug: UIElement PerformanceDebug not found, using the debug geometry overlay");
		return;
	}
	m_panelData.clear();
	// Code Modification - Panel Mouse
	m_mouseDown = m_mousePressed = m_dragging = false;
	m_sliderRow = -1;
	GetAsyncKeyState(VK_LBUTTON); // forget clicks made before the menu opened
	GetAsyncKeyState(VK_RBUTTON);
	m_mouse = m_testMouse = Vec2(-1.f, -1.f);
	// End of Code Modification - Panel Mouse
	m_perfTime = 0.f;
	m_panel->SetVisible(true);
}

void CPerformanceDebug::HidePanel()
{
	if (!m_panel || !gEnv->pFlashUI)
		return;
	m_panel->SetVisible(false);
	m_panel->Unload();
	m_panel = nullptr;
}

// Code Modification - Panel Mouse: The plugin reads the pointer and does the hit testing itself. Movie mouse events are not enough:
// the editor forwards no pointer movement to the UI while in game mode, and the pointer may be hidden there.
void CPerformanceDebug::HandleMouse()
{
	auto& renderer = *gEnv->pRenderer;
	// The stage is 1920 x 1080, fitted to the screen from the top left, and the panel is scaled inside it.
	const float fit = min(renderer.GetOverlayWidth() / 1920.f, renderer.GetOverlayHeight() / 1080.f);
	if (fit <= 0.f)
		return;
	const float scale = fit * 1.08f * clamp_tpl(m_uiScale, 50, 200) / 100.f;
	Vec2 mouse = m_testMouse * scale;
	if (m_testMouse.x < 0.f && gEnv->pHardwareMouse)
		gEnv->pHardwareMouse->GetHardwareMouseClientPosition(&mouse.x, &mouse.y);
	const bool moved = m_mouse.x >= 0.f && (mouse - m_mouse).GetLength2() > .5f;
	m_mouse = mouse;
	// The button is read from the system, so it works the same in the editor and the launcher.
	if (m_testMouse.x < 0.f)
	{
		DWORD process = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &process);
		const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
		const SHORT state = process == GetCurrentProcessId() ? GetAsyncKeyState(button) : 0;
		const bool down = (state & 0x8000) != 0;
		m_mousePressed = !m_mouseDown && (down || (state & 1) != 0); // the low bit catches a click shorter than a frame
		m_mouseDown = down;
	}
	const bool pressed = m_mousePressed;
	m_mousePressed = false;

	const float x = mouse.x / scale;
	const float y = mouse.y / scale;

	const int count = int(m_rows.size());
	if (!count)
		return;

	// Scroll bar: click or drag. The thumb keeps the point where it was grabbed; a click on the track centres it there.
	const float pixelsPerRow = (listBottom - listTop) / float(count);
	const float thumbTop = listTop + m_firstVisible * pixelsPerRow;
	const float thumbHeight = (VisibleEnd(m_firstVisible) - m_firstVisible) * pixelsPerRow;
	const bool scrollable = m_firstVisible > 0 || VisibleEnd(m_firstVisible) < count;
	if (pressed && scrollable && x >= 404.f && x <= 428.f && y >= listTop && y <= listBottom)
	{
		m_dragging = true;
		m_pinned = m_scrolling = false; // Code Modification - Menu Motion
		m_dragOffset = y >= thumbTop && y <= thumbTop + thumbHeight ? y - thumbTop : thumbHeight / 2;
	}
	if (m_dragging)
	{
		int last = 0;
		while (last < count - 1 && VisibleEnd(last) < count)
			++last;
		m_firstVisible = clamp_tpl(int(floorf((y - m_dragOffset - listTop) / pixelsPerRow + .5f)), 0, last);
		// The selection follows the view, otherwise the list would jump back to it.
		m_focus = clamp_tpl(m_focus, m_firstVisible, VisibleEnd(m_firstVisible) - 1);
		m_dragging = m_mouseDown;
		return;
	}

	// Sliders: a press on the track starts a drag that follows the pointer until the button is released.
	if (pressed)
		for (const auto& slot : m_slots)
			if (slot.first < count && SliderFraction(m_rows[slot.first]) >= 0.f
				&& x >= sliderLeft - 8.f && x <= sliderLeft + sliderWidth + 4.f && y >= slot.second + 17.f && y < slot.second + 34.f)
				m_sliderRow = m_focus = slot.first;
	if (m_sliderRow >= 0 && m_sliderRow < count && SliderFraction(m_rows[m_sliderRow]) >= 0.f)
	{
		const Row& row = m_rows[m_sliderRow];
		const float step = row.step > 0.f ? row.step : 1.f;
		const float wanted = row.low + clamp_tpl((x - sliderLeft) / sliderWidth, 0.f, 1.f) * (row.high - row.low);
		const float value = clamp_tpl(row.low + floorf((wanted - row.low) / step + .5f) * step, row.low, row.high);
		// Code Modification - Voxel GI Rows: These sliders write the level value instead of a console variable.
		const float current = row.voxel ? ReadVoxel(*row.voxel) : CVar(row.cvar)->GetFVal();
		if (fabs_tpl(value - current) > step * .01f)
		{
			if (row.voxel)
				SetVoxel(*row.voxel, value);
			else
				SetVariable(row.cvar, value);
			BuildRows();
		}
		// End of Code Modification - Voxel GI Rows
		if (!m_mouseDown)
			m_sliderRow = -1;
		KeepFocusVisible();
		return;
	}
	m_sliderRow = -1;

	// Code Modification - Menu Feedback
	m_hoverHeader = -1;
	for (const auto& header : m_headers)
		if (header.first < count && x >= 29.f && x <= 408.f && y >= header.second && y < header.second + sectionHeight - 5.f)
			m_hoverHeader = header.first;
	// End of Code Modification - Menu Feedback
	// Code Modification - Menu Motion: A click on a category header scrolls that category to the top of the list.
	if (pressed)
		for (const auto& header : m_headers)
			if (header.first < count && x >= 29.f && x <= 408.f && y >= header.second && y < header.second + sectionHeight - 5.f)
			{
				ScrollToSection(header.first);
				return;
			}
	// End of Code Modification - Menu Motion

	for (const auto& slot : m_slots)
	{
		const int row = slot.first;
		const float top = slot.second;
		if (row >= count || x < 29.f || x > 408.f || y < top - 1.f || y >= top + rowHeight - 1.f)
			continue;
		if (moved || pressed)
			m_focus = row;
		if (pressed)
		{
			const bool onArrows = y >= top + 4.f && y <= top + 32.f;
			// Code Modification - Menu Feedback: Every level draws the same arrow buttons, so one split serves all rows.
			const float split = 380.f; // the two 21 x 17 buttons sit at 359 and 380 and end at 401, 12 units clear of the scroll bar
			if (onArrows && x >= 357.f && x < split)
			{
				MarkPress(row, -1);
				Adjust(m_rows[row], -1);
			}
			else if (onArrows && x >= split && x < 403.f)
			{
				MarkPress(row, 1);
				Adjust(m_rows[row], 1);
			}
			// End of Code Modification - Menu Feedback
			else if (m_rows[row].action == Action::Restore)
				Adjust(m_rows[row], 0);
			BuildRows();
		}
		break;
	}
	KeepFocusVisible();
}

// 0..1 position of a numeric range on its slider, or -1 for a row without one. The menu size row has no slider because the
// panel would resize under the pointer while it is dragged.
float CPerformanceDebug::SliderFraction(const Row& row) const
{
	// Code Modification - Voxel GI Rows
	if (row.action == Action::Voxel)
		return row.voxel->flag ? -1.f : clamp_tpl((ReadVoxel(*row.voxel) - row.low) / (row.high - row.low), 0.f, 1.f);
	// End of Code Modification - Voxel GI Rows
	if (row.action != Action::Variable || row.names || row.high <= row.low || std::strcmp(row.cvar, "pd_ui_scale") == 0)
		return -1.f;
	return clamp_tpl((CVar(row.cvar)->GetFVal() - row.low) / (row.high - row.low), 0.f, 1.f);
}

// Code Modification - Voxel GI Rows: Keep the first value of each edited row, so restoring touches only what the menu changed.
void CPerformanceDebug::SetVoxel(const VoxelEntry& entry, float value)
{
	if (std::none_of(m_savedVoxel.begin(), m_savedVoxel.end(), [&entry](const std::pair<const VoxelEntry*, float>& saved) { return saved.first == &entry; }))
		m_savedVoxel.emplace_back(&entry, ReadVoxel(entry));
	WriteVoxel(entry, value);
}
// End of Code Modification - Voxel GI Rows

// Code Modification - SVOGI Bounces: SVOGI Advanced starts at two bounces when the panel switches a level saved in another system
// to it. Such a level's saved bounce count was clamped to one (Basic) or unused (the probe systems), so it carries no choice for
// Advanced; a level saved in Advanced keeps its own value. The raised value is a session edit like any other row: the row still
// adjusts it, Restore and leaving the game give the level value back, and leaving Advanced returns it at once, because Basic
// would clamp it anyway and the probe systems do not read it. The second bounce costs the 3D engine one more voxel radiance pool
// (GPU memory) and its cached propagation updates.
const VoxelEntry& BounceEntry()
{
	return *std::find_if(std::begin(voxelEntries), std::end(voxelEntries), [](const VoxelEntry& entry)
	{
		return entry.integer == &ITimeOfDay::TotalIllumAdv::numberOfBounces;
	});
}

// Code Modification - Ambient Occlusion Rows: Same reading and writing rules as SerializeAmbientOcclusion in
// TimeOfDayConstants.cpp, so the menu and the Environment Editor agree on the console values.
AOState CPerformanceDebug::ReadAO() const
{
	AOState state{};
	// e_ti_ProbeGI_NativeAO -1 hands the profile views back to the renderer settings (ScreenSpaceObscurance.cpp:27-39).
	state.probeProfile = m_probeAoView && CVar("e_ti_ProbeGI_NativeAO") && ReadInt("e_ti_ProbeGI_NativeAO", 1) >= 0;
	state.enabled = state.probeProfile ? "e_ti_ProbeGI_NativeAO" : "r_ssdo";
	state.method = state.probeProfile ? "e_ti_ProbeGI_AOMethod" : "r_ssdoMethod";
	const bool on = ReadInt(state.enabled) > 0;
	const int method = clamp_tpl(ReadInt(state.method), 0, 4);
	const int partner = clamp_tpl(ReadInt("r_RTAO_ScreenDetail"), 0, 3);
	// In a profile view a renderer-wide r_ssdoMethod 4 also selects the rays (ScreenSpaceObscurance.cpp:49).
	state.ray = on && (method == 4 || (state.probeProfile && ReadInt("r_ssdoMethod") == 4));
	state.screen = on && (!state.ray || partner != 0);
	state.screenMethod = state.ray ? AOPartnerMethod(partner) : method;
	return state;
}

void CPerformanceDebug::WriteAO(bool ray, bool screen, int screenMethod)
{
	const AOState state = ReadAO();
	if (!ray && !screen)
	{
		SetVariable(state.enabled, 0);
		return;
	}
	SetVariable(state.enabled, 1);
	if (ray)
	{
		SetVariable(state.method, 4);
		SetVariable("r_RTAO_ScreenDetail", screen ? float(AOPartnerOf(screenMethod)) : 0.f);
		return;
	}
	SetVariable(state.method, float(screenMethod));
	SetVariable("r_RTAO_ScreenDetail", 0);
	// Without this the renderer-wide RTAO choice would keep the rays on in a profile view.
	if (state.probeProfile && ReadInt("r_ssdoMethod") == 4)
		SetVariable("r_ssdoMethod", float(screenMethod));
}
// End of Code Modification - Ambient Occlusion Rows

void CPerformanceDebug::ApplyAdvancedBounceDefault()
{
	auto* time = m_level ? TimeOfDay() : nullptr;
	if (!time)
		return;
	const auto lighting = ReadLighting(*time);
	const bool advanced = EffectiveDiffuseMode(lighting) == int(Diffuse::Advanced);
	if (!advanced)
	{
		ReleaseAdvancedBounceDefault();
		return;
	}
	const VoxelEntry& bounces = BounceEntry();
	if (!m_raisedBounces && LevelDiffuseMode(lighting) != int(Diffuse::Advanced) && ReadVoxel(bounces) < 2.f)
	{
		SetVoxel(bounces, 2.f);
		m_raisedBounces = true;
	}
}

void CPerformanceDebug::ReleaseAdvancedBounceDefault()
{
	if (!m_raisedBounces)
		return;
	m_raisedBounces = false;
	const VoxelEntry* bounces = &BounceEntry();
	const auto saved = std::find_if(m_savedVoxel.begin(), m_savedVoxel.end(), [bounces](const std::pair<const VoxelEntry*, float>& value) { return value.first == bounces; });
	if (saved == m_savedVoxel.end())
		return;
	if (m_level)
		WriteVoxel(*bounces, saved->second);
	m_savedVoxel.erase(saved);
}
// End of Code Modification - SVOGI Bounces

// End of Code Modification - Panel Mouse

void CPerformanceDebug::UpdatePanel()
{
	auto& renderer = *gEnv->pRenderer;
	const float now = gEnv->pTimer->GetAsyncCurTime();
	if (m_perfText.empty() || now - m_perfTime > .25f)
	{
		const auto type = renderer.GetRenderType();
		const char* api = type == ERenderType::Direct3D11 ? "DX11" : type == ERenderType::Direct3D12 ? "DX12" : "Other renderer";
		const float ms = gEnv->pTimer->GetRealFrameTime() * 1000;
		m_perfText.Format("%s   |   %.1f ms   /   %.0f FPS", api, ms, ms > 0 ? 1000 / ms : 0);
		m_perfTime = now;
	}

	const int count = int(m_rows.size());
	const int start = m_firstVisible;
	const int end = VisibleEnd(start);
	float thumbTop = listTop;
	float thumbHeight = 0.f;
	if (count && (start > 0 || end < count))
	{
		const float pixelsPerRow = (listBottom - listTop) / float(count);
		thumbTop = listTop + start * pixelsPerRow;
		thumbHeight = (end - start) * pixelsPerRow;
	}
	// Code Modification - Menu Motion: While a category scrolls into place the list is drawn at a pixel offset between the old and
	// the new top, decelerating (ease-out cubic) as it arrives; the scroll bar thumb follows the same curve. Rows half out of the
	// list fade away so they do not cover the header or the footer. At rest the list keeps the original row layout.
	float offset = RestOffset(start);
	float eased = 1.f;
	if (m_scrolling)
	{
		const float progress = clamp_tpl((now - m_scrollStart) / scrollSeconds, 0.f, 1.f);
		eased = 1.f - powf(1.f - progress, 3.f);
		offset = m_scrollFrom + (offset - m_scrollFrom) * eased;
		thumbTop = m_thumbFrom + (thumbTop - m_thumbFrom) * eased;
		thumbHeight = m_thumbHeightFrom + (thumbHeight - m_thumbHeightFrom) * eased;
		m_scrolling = progress < 1.f;
	}
	m_drawnOffset = offset;
	m_drawnThumb = thumbTop;
	m_drawnThumbHeight = thumbHeight;
	const float fade = FadeValue();
	// End of Code Modification - Menu Motion
	string data;
	data.Format("H\t%s\t%d x %d render%s   /   %d x %d output\t%s\t%d / %d\t%.0f\t%.0f\t%.2f\t%.0f\t%.1f",
		m_perfText.c_str(), renderer.GetWidth(), renderer.GetHeight(), ReadInt("r_DLSS_RenderWidth") > 0 ? " (DLSS)" : "",
		renderer.GetOverlayWidth(), renderer.GetOverlayHeight(), Note().c_str(), m_focus + 1, count, thumbTop, thumbHeight,
		clamp_tpl(m_uiScale, 50, 200) / 100.f, fade * 100.f, (fade - 1.f) * slidePixels); // Code Modification - Menu Motion

	m_slots.clear();
	m_headers.clear(); // Code Modification - Menu Motion
	string line;
	// Code Modification - Menu Motion: One pass for both layouts. At rest the rows from 'start' to 'end' follow each other, with
	// the header of the first row on top; while scrolling every row and true category header is placed by its content position.
	const auto arrowsOf = [](const Row& row)
	{
		return row.action != Action::Restore && row.action != Action::DLSSInfo
			&& row.action != Action::FrameGenerationNote && row.action != Action::ReflexNote;
	};
	// Visible part of an item: 1 inside the list, falling to 0 when half of it has left the list.
	const auto visibility = [](float top, float height)
	{
		const float outside = max(listTop - top, top + height - listBottom);
		return outside <= 0.f ? 1.f : 1.f - 2.f * outside / height;
	};
	const int first = m_scrolling ? 0 : start;
	const int last = m_scrolling ? count : end;
	int sections = 0;
	int rows = 0;
	float y = listTop;
	for (int i = first; i < last; ++i)
	{
		const auto& row = m_rows[i];
		if (m_scrolling)
			y = listTop + ContentTop(i) - offset;
		if (StartsSection(i, first))
		{
			const float top = y - (m_scrolling ? sectionHeight : 0.f);
			const float alpha = visibility(top, sectionHeight);
			if (alpha > 0.f && sections < 14)
			{
				// Code Modification - Menu Feedback: last field marks the header under the pointer.
				line.Format("\nS\t%s\t%.1f\t%.0f\t%d", row.section, top, alpha * 100.f, i == m_hoverHeader ? 1 : 0);
				// End of Code Modification - Menu Feedback
				data += line;
				m_headers.emplace_back(i, top);
				++sections;
			}
			if (!m_scrolling)
				y += sectionHeight;
		}
		const float alpha = visibility(y, rowHeight);
		if (alpha > 0.f && rows < 22)
		{
			// Code Modification - Menu Row Levels: level and parent flag for the indent, guide lines and bold label.
			line.Format("\nR\t%.1f\t%s\t%s\t%d\t%.3f\t%d\t%d\t%d\t%.0f", y, row.label, Value(row).c_str(), i == m_focus ? 1 : 0,
				SliderFraction(row), arrowsOf(row) ? 1 : 0, row.level, row.parent ? 1 : 0, alpha * 100.f);
			// End of Code Modification - Menu Row Levels
			// Code Modification - Menu Feedback: 1 or 2 while the left or right arrow of this row shows its press.
			line.AppendFormat("\t%d", i == m_pressRow && now - m_pressTime < pressSeconds ? (m_pressSide < 0 ? 1 : 2) : 0);
			// End of Code Modification - Menu Feedback
			data += line;
			m_slots.emplace_back(i, y);
			++rows;
		}
		y += rowHeight;
	}
	// End of Code Modification - Menu Motion
	if (data == m_panelData)
		return;
	SUIArguments args;
	args.AddArgument(data);
	if (m_panel->CallFunction("SetPanel", args))
		m_panelData = data;
}
// End of Code Modification - Scaleform Panel

// Code Modification - Menu Motion: The fade value follows the time since the last open or close, so a frame rate change only
// changes how many steps are drawn. Opening decelerates into place (ease-out); closing accelerates away (ease-in). Reversing
// mid-way starts from the current value and takes the remaining part of the time.
void CPerformanceDebug::StartFade(float target)
{
	m_fadeFrom = FadeValue();
	m_fadeTarget = target;
	m_fadeStart = gEnv->pTimer->GetAsyncCurTime();
}

float CPerformanceDebug::FadeValue() const
{
	const float distance = fabs_tpl(m_fadeTarget - m_fadeFrom);
	if (distance <= 0.f || !gEnv->pTimer)
		return m_fadeTarget;
	const float progress = clamp_tpl((gEnv->pTimer->GetAsyncCurTime() - m_fadeStart) / (fadeSeconds * distance), 0.f, 1.f);
	const float eased = m_fadeTarget > m_fadeFrom ? 1.f - powf(1.f - progress, 3.f) : powf(progress, 3.f);
	return m_fadeFrom + (m_fadeTarget - m_fadeFrom) * eased;
}

// Top of a row in the whole list, as if it were drawn from y = 0 with every category header in place.
float CPerformanceDebug::ContentTop(int row) const
{
	float y = 0.f;
	for (int i = 0; i <= row && i < int(m_rows.size()); ++i)
	{
		if (StartsSection(i, 0))
			y += sectionHeight;
		if (i < row)
			y += rowHeight;
	}
	return y;
}

// The clicked header may be the repeated one on top of a list that starts inside a category, so the scroll goes to the first
// row of that category. A category near the end is pinned there with empty space below, so every category can reach the top.
void CPerformanceDebug::ScrollToSection(int row)
{
	const int count = int(m_rows.size());
	if (row < 0 || row >= count)
		return;
	while (row > 0 && !StartsSection(row, 0))
		--row;
	m_scrollFrom = m_drawnOffset;
	m_thumbFrom = m_drawnThumb;
	m_thumbHeightFrom = m_drawnThumbHeight;
	m_scrollStart = gEnv->pTimer->GetAsyncCurTime();
	m_focus = row;
	m_firstVisible = row;
	int last = 0;
	while (last < count - 1 && VisibleEnd(last) < count)
		++last;
	m_pinned = row > last;
	m_scrolling = fabs_tpl(RestOffset(row) - m_scrollFrom) > .5f;
}
// End of Code Modification - Menu Motion

void CPerformanceDebug::Draw() const
{
	auto& renderer = *gEnv->pRenderer;
	auto* aux = renderer.GetIRenderAuxGeom();
	if (!aux)
		return;
	const SAuxGeomRenderFlags previous = aux->GetRenderFlags();
	// The 2D geometry sorts before the text and both use display pixels.
	const float scale = min(renderer.GetOverlayWidth() / 1500.f, renderer.GetOverlayHeight() / 1000.f);
	aux->SetRenderFlags(SAuxGeomRenderFlags(e_Mode2D | e_AlphaBlended | e_CullModeNone | e_DepthTestOff | e_DepthWriteOff));
	const auto rectangle = [aux, scale](float left, float top, float right, float bottom, ColorB color)
	{
		Box(*aux, left * scale, top * scale, right * scale, bottom * scale, color);
	};
	const auto text = [aux, scale](float x, float y, float size, const ColorF& color, const char* label)
	{
		aux->Draw2dLabel(x * scale, y * scale, size * scale, color, false, "%s", label);
	};
	const ColorF white(.96f, .96f, .96f, 1.f);
	const ColorF muted(.74f, .74f, .74f, 1.f);
	const ColorF sectionColor(.84f, .84f, .84f, 1.f);
	// Stack each value under its label to keep every control readable in a narrow overlay.
	rectangle(18, 18, 426, panelBottom, ColorB(8, 8, 8, 255));
	rectangle(34, 98, 410, 99, ColorB(84, 84, 84, 255));
	text(34, 31, 2.05f, white, "Performance Debug");
	const auto type = renderer.GetRenderType();
	const char* api = type == ERenderType::Direct3D11 ? "DX11" : type == ERenderType::Direct3D12 ? "DX12" : "Other renderer";
	const float ms = gEnv->pTimer->GetRealFrameTime() * 1000;
	text(34, 59, 1.32f, muted, string().Format("%s   |   %.1f ms   /   %.0f FPS", api, ms, ms > 0 ? 1000 / ms : 0).c_str());
	// Code Modification - DLSS Upscaler: Name the owner of the render size so a DLSS input is not mistaken for native scale.
	text(34, 77, 1.28f, muted, string().Format("%d x %d render%s   /   %d x %d output",
		renderer.GetWidth(), renderer.GetHeight(), ReadInt("r_DLSS_RenderWidth") > 0 ? " (DLSS)" : "",
		renderer.GetOverlayWidth(), renderer.GetOverlayHeight()).c_str());
	// End of Code Modification - DLSS Upscaler

	const int start = m_firstVisible;
	const int end = VisibleEnd(start);
	if (start > 0 || end < int(m_rows.size()))
	{
		const float pixelsPerRow = (listBottom - listTop) / float(m_rows.size());
		const float thumbTop = listTop + start * pixelsPerRow;
		rectangle(415, listTop, 419, listBottom, ColorB(35, 35, 35, 255));
		rectangle(415, thumbTop, 419, thumbTop + (end - start) * pixelsPerRow, ColorB(148, 148, 148, 255));
	}
	float y = listTop;
	for (int i = start; i < end; ++i)
	{
		const auto& row = m_rows[i];
		if (StartsSection(i, start))
		{
			rectangle(29, y, 408, y + 21, ColorB(34, 34, 34, 255));
			rectangle(29, y, 32, y + 21, ColorB(149, 149, 149, 255));
			rectangle(32, y + 20, 408, y + 21, ColorB(64, 64, 64, 255));
			text(39, y + 2, 1.35f, sectionColor, row.section);
			y += sectionHeight;
		}
		if (i == m_focus)
			rectangle(29, y - 1, 408, y + 34, ColorB(53, 53, 53, 255));
		text(39, y, 1.35f, white, row.label);
		text(49, y + 17, 1.26f, i == m_focus ? white : muted, Value(row).c_str());
		y += rowHeight;
	}
	const string note = Note();
	rectangle(34, listBottom + 8, 410, listBottom + 9, ColorB(84, 84, 84, 255));
	if (!note.empty())
		text(34, panelBottom - 52, 1.19f, muted, note.c_str());
	text(34, panelBottom - 34, 1.22f, muted, "Wheel / Up / Down  Scroll    Left / Right  Adjust");
	text(34, panelBottom - 16, 1.22f, muted, "Enter  Restore    I / Esc  Close");
	text(348, panelBottom - 16, 1.22f, muted, string().Format("%d / %d", m_focus + 1, int(m_rows.size())).c_str());
	aux->SetRenderFlags(previous);
}

// Code Modification - Scaleform Panel: Moved out of Draw so both views show the same note.
string CPerformanceDebug::Note() const
{
	const auto type = gEnv->pRenderer->GetRenderType();
	string note = m_message;
	if (note.empty() && m_level && TimeOfDay())
	{
		const auto lighting = ReadLighting(*TimeOfDay());
		// Code Modification - Session GI Selectors: Notes follow the effective selection; the probe host also runs on DX12.
		if (!SvoApplied() && EffectiveReflections(lighting) != Reflection::Default)
			note = "Voxel and RT depend on Total Illumination.";
		else if (ITimeOfDay::UsesProbeGIHost(EffectiveDiffuseMode(lighting)) && type != ERenderType::Direct3D11 && type != ERenderType::Direct3D12)
			note = "Probe GI falls back to Advanced on this renderer.";
		// End of Code Modification - Session GI Selectors
		else if (lighting.preserveLegacyFullDiffuse && m_rows[m_focus].action == Action::DiffuseGI)
			note = "This level retains legacy Full GI compatibility.";
	}
	return note;
}
// End of Code Modification - Scaleform Panel

void CPerformanceDebug::LogStatus()
{
	BuildRows();
	auto& renderer = *gEnv->pRenderer;
	CryLogAlways("Performance Debug: %s, render %d x %d, output %d x %d, level=%d",
		m_open ? "open" : "closed", renderer.GetWidth(), renderer.GetHeight(), renderer.GetOverlayWidth(), renderer.GetOverlayHeight(), m_level);
	CryLogAlways("Performance Debug: view=%s", m_panel ? "Scaleform" : "debug geometry"); // Code Modification - Scaleform Panel
	CryLogAlways("Performance Debug: input captured=%d cursor requested=%d cursor visible=%d",
		m_input && m_input->GetExclusiveListener() == this, m_cursor != nullptr,
		gEnv->pHardwareMouse && gEnv->pHardwareMouse->IsCursorVisible());
	CryLogAlways("Performance Debug: visible rows %d-%d of %d, selected %d", m_firstVisible + 1,
		VisibleEnd(m_firstVisible), int(m_rows.size()), m_focus + 1);
	CryLogAlways("Performance Debug: TI apply=%d active=%d, SSR=%d, level Probe methods=%d", ReadInt("e_svoTI_Apply"), ReadInt("e_svoTI_Active"), ReadInt("r_SSReflections"), HasProbeMethods());
	// Code Modification - DLSS Upscaler: Log the ownership of AA and scaling next to the session GI selectors.
	CryLogAlways("Performance Debug: DLSS status=%d enable=%d preset=%d scale=%d model=%d input %d x %d; AA=%d, custom %d x %d; r_GI=%d r_GI_ProbeMethod=%d r_GI_Reflections=%d",
		ReadInt("r_DLSS_Status", -1), ReadInt("r_DLSS_Enable", -1), ReadInt("r_DLSS_QualityPreset", -1), ReadInt("r_DLSS_ScalePercent", -1),
		ReadInt("r_DLSS_Model", -1), ReadInt("r_DLSS_RenderWidth"), ReadInt("r_DLSS_RenderHeight"), ReadInt("r_AntialiasingMode"),
		ReadInt("r_CustomResWidth"), ReadInt("r_CustomResHeight"), ReadInt("r_GI", -99), ReadInt("r_GI_ProbeMethod", -99), ReadInt("r_GI_Reflections", -99));
	// End of Code Modification - DLSS Upscaler
	// Code Modification - DLSS Reflex and Frame Generation: Log what the runtime grants next to the requested values.
	CryLogAlways("Performance Debug: FG=%d (max %d, target %.0f FPS) Reflex=%d (FPS limit %d); render %d x %d / output %d x %d",
		ReadInt("r_DLSS_FG", -99), ReadInt("r_DLSS_FrameGenMax", -1), CVar("r_DLSS_FG_TargetFPS") ? CVar("r_DLSS_FG_TargetFPS")->GetFVal() : -1.f,
		ReadInt("r_DLSS_Reflex", -99), ReadInt("r_DLSS_ReflexFPSLimit", -1), gEnv->pRenderer->GetWidth(), gEnv->pRenderer->GetHeight(),
		gEnv->pRenderer->GetOverlayWidth(), gEnv->pRenderer->GetOverlayHeight());
	// End of Code Modification - DLSS Reflex and Frame Generation
	// Code Modification - GI Off and Reflection Denoiser: The values the 3D engine resolves for GI Off and the reflection denoiser.
	// Code Modification - Session GI Renumbering: Also log the GI system and reflection path the menu resolves from the console
	// numbers, so a capture can be checked against the selector without knowing the internal enums.
	string resolved = "resolved n/a";
	if (m_level && TimeOfDay())
	{
		const auto lighting = ReadLighting(*TimeOfDay());
		const Reflection reflections = EffectiveReflections(lighting);
		const int sessionReflections = ReadInt("r_GI_Reflections", -1);
		const bool reflectionsOff = sessionReflections == giReflectionsOffSelection || (sessionReflections < 0 && lighting.reflections == Reflection::Off);
		resolved.Format("resolved GI=%s reflections=%s", GISystemName(EffectiveDiffuseMode(lighting)),
			reflectionsOff ? "Off" : unsigned(reflections) < CRY_ARRAY_COUNT(reflectionNames) ? reflectionNames[int(reflections)] : "Unknown");
	}
	CryLogAlways("Performance Debug: GI apply=%d integration=%d reflection method=%d RT denoiser=%d | %s",
		ReadInt("e_svoTI_Apply", -1), ReadInt("e_svoTI_IntegrationMode", -1), ReadInt("e_svoTI_ReflectionMethod", -1), ReadInt("r_RT_Reflections_Denoiser", -1),
		resolved.c_str());
	// End of Code Modification - Session GI Renumbering
	// End of Code Modification - GI Off and Reflection Denoiser
	if (m_level && TimeOfDay())
	{
		const auto lighting = ReadLighting(*TimeOfDay());
		const auto* depth = CVar("e_svoTI_SSDepthTrace");
		CryLogAlways("Performance Debug: level GI=%d, reflections=%d, legacy composition=%d, legacy full=%d; renderer GI=%d, reflections=%d, Depth Trace=%.2f",
			lighting.diffuseMode, int(lighting.reflections), lighting.preserveLegacyReflectionComposition, lighting.preserveLegacyFullDiffuse,
			ReadInt("e_svoTI_IntegrationMode", -1), ReadInt("e_svoTI_ReflectionMethod", -1), depth ? depth->GetFVal() : 0.f);
		const int actual = MatchedReflectionPreset();
		const int preset = actual >= 0 ? actual : m_reflectionPresetChoice;
		if (EffectiveReflections(lighting) == Reflection::RayTracing && preset >= 0) // Code Modification - Session GI Selectors
			for (const auto& setting : ReflectionSettings(reflectionPresets[preset]))
				if (const auto* var = CVar(setting.name))
					CryLogAlways("Performance Debug: %s = %.4g (selected RT preset %.4g)", setting.name, var->GetFVal(), setting.value);
	}
	// Code Modification - Graphics Preset Effects: Include live values in the existing readback command.
	if (useExtendedGraphicsPresets)
		for (const auto& effect : graphicsEffects)
			if (const auto* var = CVar(effect.name))
				CryLogAlways("Performance Debug: %s = %d", effect.name, var->GetIVal());
	for (const auto& row : m_rows)
		CryLogAlways("Performance Debug: %s%s = %s", &row == &m_rows[m_focus] ? "> " : "", row.label, Value(row).c_str());
}

void CPerformanceDebug::ConsoleCommand(IConsoleCmdArgs* args)
{
	if (!s_instance || !gEnv->pRenderer)
		return;
	auto& menu = *s_instance;
	const char* command = args->GetArgCount() > 1 ? args->GetArg(1) : "toggle";
	if (std::strcmp(command, "toggle") == 0)
		menu.SetOpen(!menu.m_open);
	else if (std::strcmp(command, "open") == 0)
		menu.SetOpen(true);
	else if (std::strcmp(command, "close") == 0)
		menu.SetOpen(false);
	else if (std::strcmp(command, "status") == 0)
		menu.LogStatus();
	// Code Modification - Menu Motion: One line per call with the animation state, for automated captures of the curves.
	else if (std::strcmp(command, "motion") == 0)
	{
		string headers;
		for (const auto& header : menu.m_headers)
			if (header.first < int(menu.m_rows.size()))
				headers += string().Format(" [%s %.1f]", menu.m_rows[header.first].section, header.second);
		string levels;
		for (const auto& slot : menu.m_slots)
			if (slot.first < int(menu.m_rows.size()) && menu.m_rows[slot.first].level > 0)
				levels += string().Format(" [%s %d]", menu.m_rows[slot.first].label, menu.m_rows[slot.first].level);
		CryLogAlways("Performance Debug motion: t=%.3f open=%d closing=%d panel=%d fade=%.3f offset=%.1f first=%d focus=%d scrolling=%d pinned=%d thumb=%.1f/%.1f headers:%s levels:%s",
			gEnv->pTimer->GetAsyncCurTime(), menu.m_open, menu.m_closing, menu.m_panel != nullptr, menu.FadeValue(), menu.m_drawnOffset,
			menu.m_firstVisible, menu.m_focus, menu.m_scrolling, menu.m_pinned, menu.m_drawnThumb, menu.m_drawnThumbHeight,
			headers.c_str(), levels.c_str());
	}
	// End of Code Modification - Menu Motion
	else if (std::strcmp(command, "restore") == 0)
		menu.Restore();
	// Code Modification - Panel Mouse: Automated tests drive the panel without a real pointer, in panel units:
	// pd_menu mouse <x> <y or @row label> <button down>.
	else if (menu.m_open && std::strcmp(command, "mouse") == 0 && args->GetArgCount() == 5)
	{
		const char* y = args->GetArg(3);
		menu.m_testMouse = Vec2(float(atof(args->GetArg(2))), float(atof(y)));
		if (y[0] == '@')
			for (const auto& slot : menu.m_slots)
				if (slot.first < int(menu.m_rows.size()) && SameLabel(menu.m_rows[slot.first].label, y + 1))
					menu.m_testMouse.y = slot.second + 25.f; // inside both the arrows and the slider of that row
		// Code Modification - Menu Motion: '#<category>' aims at a drawn category header.
		if (y[0] == '#')
			for (const auto& header : menu.m_headers)
				if (header.first < int(menu.m_rows.size()) && SameLabel(menu.m_rows[header.first].section, y + 1))
					menu.m_testMouse.y = header.second + 10.f;
		// End of Code Modification - Menu Motion
		const bool down = atoi(args->GetArg(4)) != 0;
		menu.m_mousePressed |= down && !menu.m_mouseDown;
		menu.m_mouseDown = down;
	}
	// End of Code Modification - Panel Mouse
	else if (menu.m_open && std::strcmp(command, "focus") == 0 && args->GetArgCount() == 3)
	{
		menu.BuildRows();
		const auto row = std::find_if(menu.m_rows.begin(), menu.m_rows.end(), [args](const Row& item)
		{
			return SameLabel(item.label, args->GetArg(2));
		});
		if (row != menu.m_rows.end())
		{
			menu.m_focus = int(row - menu.m_rows.begin());
			menu.KeepFocusVisible();
		}
	}
	else if (menu.m_open)
	{
		struct Key { const char* command; EKeyId key; };
		const Key keys[] = { {"up", eKI_Up}, {"down", eKI_Down}, {"wheelup", eKI_MouseWheelUp}, {"wheeldown", eKI_MouseWheelDown}, {"left", eKI_Left}, {"right", eKI_Right} };
		for (const auto& key : keys)
			if (std::strcmp(command, key.command) == 0)
			{
				menu.Navigate(key.key);
				break;
			}
	}
}

CRYREGISTER_SINGLETON_CLASS(CPerformanceDebug)
// End of Code Modification - Performance Debug

