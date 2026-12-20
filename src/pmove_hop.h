// pmove's world (pmove.h) over a full hop::simulator: pmove_lite.h's world, with hop's simulator
// in place of hop::lite's. It has the same members and answers alike, so a game picks one or the
// other by type and changes nothing else:
//
//   world w; w.attach(sim, level); w.add(player);                 // once
//   pmove::tick(player, command, w, config); w.place(player);     // each tick
//
// The level is the same object either way: a hop::lite::traceable, which is hop's own
// simple_traceable, so attach() gives it to the simulator through hop::make_traceable, the
// shape of a static solid. So a trace that meets only the level gives what lite gives. What full hop adds is its bodies: anything else in the simulator, turning
// and stacking, which the player meets as it meets lite's bodies, backed off by DIST_EPSILON.
//
// The player is a static solid, the box of hull 1: hop never moves it, pmove does, and place()
// puts it where pmove left the player, with its velocity. Units as pmove_lite.h's: map units for
// pmove, metres for the simulator.
//
// It takes hop's simulator, so it takes what that needs: the heap (solids are shared_ptrs) and
// libstdc++. Level is anything that is a hop::lite::traceable<F> and answers
//
//   bool liquid_at(const hop::fixed16 u[3]) const    // u in map units
#pragma once
#include <memory>
#include <stdint.h>

#include <hop/hop.h>
#include <hop/traceables/simple_traceable_adapter.h>

#include "pmove_lite.h"

namespace pmove_hop {

using F = pmove_lite::F;
using V = pmove_lite::V;

template <typename Level, int32_t UnitsPerMetre = 40> struct world : pmove_lite::counters {
	using simulator = hop::simulator<F>;
	using solid = hop::solid<F>;
	simulator * sim = nullptr;
	const Level * level = nullptr;
	std::shared_ptr<solid> level_solid; // the level, as a static solid in sim
	std::shared_ptr<solid> self; // the player's solid, the mover of its own traces

	// Over sim, the level a static solid in it.
	void attach(simulator * s, Level * l) {
		sim = s;
		level = l;
		level_solid = std::make_shared<solid>();
		level_solid->add_shape(std::make_shared<hop::shape<F>>(hop::make_traceable(l)));
		level_solid->set_infinite_mass();
		level_solid->set_coefficient_of_gravity(F {});
		sim->add_solid(level_solid);
	}

	// The player's solid, where p is: static, as pmove moves it.
	void add(const pmove::player & p) {
		const V h = pmove_lite::hull_half<UnitsPerMetre>();
		hop::aa_box<F> box;
		box.mins = V(-h.x, -h.y, -h.z);
		box.maxs = h;
		self = std::make_shared<solid>();
		self->add_shape(std::make_shared<hop::shape<F>>(box));
		self->set_infinite_mass();
		self->set_coefficient_of_gravity(F {});
		self->set_position(pmove_lite::to_metres<UnitsPerMetre>(p.origin));
		sim->add_solid(self);
	}

	// After a tick: the solid where pmove left the player, moving as it moves.
	void place(const pmove::player & p) {
		self->set_position(pmove_lite::to_metres<UnitsPerMetre>(p.origin));
		self->set_velocity(pmove_lite::to_metres<UnitsPerMetre>(p.velocity));
	}

	pmove::trace_result trace(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::collision<F> col;
		sim->trace_solid(col, self.get(), segment(a, d));
		return finish(col, a, b, d);
	}
	pmove::trace_result probe(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::collision<F> col;
		sim->trace_segment(col, segment(a, d), hop::default_trace_query, self.get());
		return finish(col, a, b, d);
	}
	bool liquid_at(const F p[3]) const { return level->liquid_at(p); }

private:
	static hop::segment<F> segment(const F a[3], const F d[3]) {
		hop::segment<F> seg;
		seg.origin = pmove_lite::to_metres<UnitsPerMetre>(a);
		seg.direction = pmove_lite::to_metres<UnitsPerMetre>(d);
		return seg;
	}

	// hop names the solid a trace met its collision's collider.
	pmove::trace_result finish(const hop::collision<F> & col, const F a[3], const F b[3], const F d[3]) {
		using pmove_lite::met;
		const met m = col.time >= F::from_int(1) ? met::nothing
		    : col.collider == level_solid.get()  ? met::level
		                                         : met::body;
		return pmove_lite::result(*this, m, col.time, col.depth, col.normal, a, b, d);
	}
};

} // namespace pmove_hop
