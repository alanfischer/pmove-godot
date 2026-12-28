// pmove's world (pmove.h) over either of hop's simulators, written once: hop::lite::simulator
// (made with HasTraceable) or the full hop::simulator. Every trace the move makes goes through the
// simulator, so the player meets its bodies (creatures, crates) as well as the level, its
// traceable. And the player is a body in it, so the bodies meet the player. pmove itself knows
// nothing of the level: only the traceable does.
//
// The two simulators take the same calls (hop's README, "Swapping hop::lite and
// hop::simulator"): the level given by set_traceable, the player a body made by add_body, moved
// by its solid's set_position and set_velocity, and traced by trace_solid and trace_segment,
// which say what they met as a solid, the level's being traceable_solid(). So which one walks is
// only the type a game gives this:
//
//   pmove_world::world<sim_t, level> w; w.attach(sim, level); w.add(player);   // once
//   pmove::tick(player, command, w, config); w.place(player);                 // each tick
//
// The player's body is static: the simulator never moves it, pmove does. After each tick,
// place() puts the body where pmove left the player, with its velocity, so a bounce off the
// player sees how fast it was moving. The bodies can't push the player, as monsters can't in
// GoldSrc, and the player pushes them only by standing in their way.
//
// Units. pmove works in map units, the simulator in metres (fixed16 holds ±32768, and lite's
// rounded-edge solve squares a body's offset times its move, which in map units runs past that).
// Each trace converts its start and move to metres, to the nearest raw, and its end back. Units to
// metres is a divide by UnitsPerMetre, rounded to nearest; metres to units a multiply, exact.
//
// What pmove gets from a trace (the player's box, hull 1's 32 x 32 x 72) or a probe (a point):
//   - against the level: what the traceable gives;
//   - against a body: the exact first contact, backed off by DIST_EPSILON as a hull trace backs
//     off a plane, so the next trace starts clear of it;
//   - started touching something and moving away from it, or along it: not blocked by it. A
//     trace that starts sunk into the level reports the way out as its normal.
// What is water is the level's: Level is a hop::lite::traceable<F> (hop's simple_traceable)
// that answers
//
//   bool liquid_at(const hop::fixed16 u[3]) const    // u in map units
//
// Integer arithmetic throughout, so the GBA and the PC agree bit for bit. Over hop::simulator it
// takes what that needs: the heap (solids are shared_ptrs) and libstdc++; over lite, neither.
#pragma once
#include <stdint.h>

#include <hop/body_flags.h>
#include <hop/fixed16.h>
#include <hop/math/rounded_box.h>
#include <hop/math/segment.h>
#include <hop/traceables/simple_traceable.h>

#include "pmove.h"

namespace pmove_world {

using F = hop::fixed16;
using V = hop::vec3<F>;

// Map units to metres, to the nearest raw; and back, exact.
template <int32_t UnitsPerMetre> F to_metres(F u) {
	const int32_t r = u.raw;
	return F::from_raw(r >= 0 ? (r + UnitsPerMetre / 2) / UnitsPerMetre : -((-r + UnitsPerMetre / 2) / UnitsPerMetre));
}
template <int32_t UnitsPerMetre> V to_metres(const F u[3]) {
	return { to_metres<UnitsPerMetre>(u[0]), to_metres<UnitsPerMetre>(u[1]), to_metres<UnitsPerMetre>(u[2]) };
}
template <int32_t UnitsPerMetre> F to_units(F m) { return F::from_raw(m.raw * UnitsPerMetre); }

// Hull 1's half extents, 16 x 16 x 36 units, in metres: the player's box.
template <int32_t UnitsPerMetre> V hull_half() {
	V half(to_metres<UnitsPerMetre>(F::from_int(16)), to_metres<UnitsPerMetre>(F::from_int(16)),
	    to_metres<UnitsPerMetre>(F::from_int(16)));
	half[pmove::up_axis] = to_metres<UnitsPerMetre>(F::from_int(pmove::feet_below_origin));
	return half;
}

struct counters {
	int traces = 0;
	int body_hits = 0; // traces stopped by a body
	int sunk = 0; // traces that started sunk into the level
};

// Simulator: a hop::lite::simulator made with HasTraceable, or a hop::simulator<F>. Level: the
// level, the simulator's traceable. UnitsPerMetre: map units to the metre, 40 by default
// (PmoveConfig's).
template <typename Simulator, typename Level, int32_t UnitsPerMetre = 40> struct world : counters {
	using simulator = Simulator;
	Simulator * sim = nullptr;
	Level * level = nullptr;
	typename Simulator::solid_ptr self; // the player's body, left out of its own traces

	// Over sim, the level its traceable.
	void attach(Simulator * s, Level * l) {
		sim = s;
		level = l;
		sim->set_traceable(l);
	}

	// The player's body, where p is: hull 1's box, static, as pmove moves it.
	void add(const pmove::player & p) {
		self = sim->add_body(hop::rounded_box<F>::box(hull_half<UnitsPerMetre>()), to_metres<UnitsPerMetre>(p.origin),
		    F {}, hop::body_static);
	}

	// After a tick: the body where pmove left the player, moving as it moves.
	void place(const pmove::player & p) {
		self->set_position(to_metres<UnitsPerMetre>(p.origin));
		self->set_velocity(to_metres<UnitsPerMetre>(p.velocity));
	}

	pmove::trace_result trace(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::simple_trace_hit<F> hit;
		return finish(sim->trace_solid(hit, self, segment(a, d)), hit, a, b, d);
	}
	pmove::trace_result probe(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::simple_trace_hit<F> hit;
		return finish(sim->trace_segment(hit, segment(a, d), self), hit, a, b, d);
	}
	// A point from a to b through the level alone, every body left out (a ray at the world's
	// geometry only).
	pmove::trace_result probe_level(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::simple_trace_hit<F> hit;
		level->trace_segment(hit, segment(a, d));
		return finish(hit.hit ? sim->traceable_solid() : typename Simulator::solid_ptr {}, hit, a, b, d);
	}
	bool liquid_at(const F p[3]) const { return level->liquid_at(p); }

private:
	static hop::segment<F> segment(const F a[3], const F d[3]) {
		hop::segment<F> seg;
		seg.origin = to_metres<UnitsPerMetre>(a);
		seg.direction = to_metres<UnitsPerMetre>(d);
		return seg;
	}

	// What the trace from a to b (d = b - a) met: nothing, the level, or a body. A body's hit
	// is backed off to DIST_EPSILON clear of it, along the normal: GoldSrc's rule for a plane.
	pmove::trace_result finish(const typename Simulator::solid_ptr & what, const hop::simple_trace_hit<F> & hit,
	    const F a[3], const F b[3], const F d[3]) {
		++traces;
		pmove::trace_result tr;
		if (!what) {
			pmove::detail::copy(tr.endpos, b);
			return tr;
		}
		const F n[3] = { hit.normal.x, hit.normal.y, hit.normal.z };
		F t = hit.time;
		if (what == sim->traceable_solid()) {
			sunk += t == F {} && hit.depth > F {};
		} else {
			++body_hits;
			const F eps = pmove::lit(0.03125); // DIST_EPSILON
			const F closing = -pmove::detail::dot(d, n);
			if (closing > F {})
				t = t * closing > eps ? t - eps / closing : F {};
		}
		tr.hit = true;
		tr.fraction = t;
		for (int i = 0; i < 3; ++i) {
			tr.endpos[i] = a[i] + d[i] * t;
			tr.normal[i] = n[i];
		}
		return tr;
	}
};

} // namespace pmove_world
