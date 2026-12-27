/**************************************************************************/
/*  test_parallel_execution.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_parallel_execution)

#include "servers/rendering/parallel_execution.h"

// Tests for the ParallelExecution rendering module switches: default
// enablement, stable script-facing ids, index lookup and runtime toggling.
namespace TestParallelExecution {

TEST_CASE("[Rendering] ParallelExecution module policy") {
	using namespace ParallelExecution;

	// Native test builds run with a threaded pool.
	REQUIRE(is_threading_available());
	REQUIRE(get_worker_thread_count() > 1);

	// Every module defaults to enabled and is addressable by its stable id.
	const PackedStringArray ids = get_module_ids();
	REQUIRE(ids.size() == MODULE_MAX);
	for (int i = 0; i < MODULE_MAX; i++) {
		Module module;
		REQUIRE(get_module_index(get_module_id((Module)i), module));
		REQUIRE(module == (Module)i);
		REQUIRE(is_enabled((Module)i));
	}

	// Runtime opt-out is respected per module and restorable.
	set_enabled(MODULE_DIRTY_AABB, false);
	CHECK_FALSE(is_enabled(MODULE_DIRTY_AABB));
	CHECK(is_enabled(MODULE_SCENE_CULL));
	set_enabled(MODULE_DIRTY_AABB, true);
	CHECK(is_enabled(MODULE_DIRTY_AABB));

	// Unknown ids are rejected.
	Module module;
	CHECK_FALSE(get_module_index(StringName("rendering.nope"), module));
}

} // namespace TestParallelExecution
