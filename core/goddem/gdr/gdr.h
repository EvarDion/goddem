/**************************************************************************/
/*  gdr.h                                                                 */
/**************************************************************************/
/* Project Goddem - GDR (Goddem GPU-Driven Rendering) stage switches.      */
/* MIT licensed, see LICENSE.txt.                                         */
/**************************************************************************/

#pragma once

#include "core/string/ustring.h"
#include "core/variant/dictionary.h"

#include <atomic>

namespace GDR {

// Master mode. Disabled is the pure CPU Forward+ path; Auto enables supported
// stages only where the workload is large enough; Enabled requests GPU stages
// wherever supported. Each stage has its own Inherit/Disabled/Enabled override
// so stages can be toggled independently for A/B testing and debugging.
enum Mode {
	MODE_DISABLED = 0,
	MODE_AUTO = 1,
	MODE_ENABLED = 2,
};

enum StageOverride {
	STAGE_INHERIT = 0,
	STAGE_DISABLED = 1,
	STAGE_ENABLED = 2,
};

enum Stage {
	STAGE_GPU_CULLING = 0,
	STAGE_GPU_OCCLUSION,
	STAGE_GPU_LOD,
	STAGE_GPU_INSTANCE_PREP,
	STAGE_GPU_INDIRECT_DRAW,
	STAGE_GPU_ANIMATION,
	STAGE_GPU_SKINNING,
	STAGE_GPU_SPATIAL_PROCESSING,
	STAGE_MAX
};

// Reads the project settings ("goddem/gdr/*") into the runtime state.
void initialize();

Mode get_mode();
void set_mode(Mode p_mode);
const char *get_mode_name(Mode p_mode);
bool parse_mode(const String &p_name, Mode &r_mode);

StageOverride get_stage_override(Stage p_stage);
void set_stage_override(Stage p_stage, StageOverride p_override);
const char *get_stage_override_name(StageOverride p_override);
bool parse_stage_override(const String &p_name, StageOverride &r_override);

const char *get_stage_key(Stage p_stage);
bool find_stage(const String &p_key, Stage &r_stage);

// Backend capability detection. Stages default to supported until a backend
// reports otherwise.
void set_stage_capability(Stage p_stage, bool p_supported);
bool is_stage_supported(Stage p_stage);

// Resolves the per-stage override against the master mode and capability.
// This is the hot-path query; the effective mask is cached and updated on any
// state change.
bool is_stage_enabled(Stage p_stage);
uint32_t get_enabled_stage_mask();

bool is_debug_validation_enabled();
void set_debug_validation_enabled(bool p_enabled);

// Diagnostics for HUD/benchmark logs: mode, per-stage override and effective
// enabled state keyed by stage key.
Dictionary get_effective_stages();

} // namespace GDR
