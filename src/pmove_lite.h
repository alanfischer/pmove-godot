// pmove's world (pmove.h) over a hop::lite world: every trace the move makes goes through the lite
// world, so the player meets the world's bodies (creatures, crates) as well as the level, the
// world's traceable. And the player is a body in the world, so the bodies meet the player. pmove
// itself knows nothing of the level: only the traceable does.
//
// The player's body is static: lite never moves it, pmove does. After each tick, place() puts the
// body where pmove left the player, with its velocity, so a bounce off the player sees how fast it
// was moving. The bodies can't push the player, as monsters can't in GoldSrc, and the player
// pushes them only by standing in their way.
//
// Units. pmove works in map units, the lite world in metres (fixed16 holds ±32768, and lite's
// rounded-edge solve squares a body's offset times its move, which in map units runs past that).
// Each trace converts its start and move to metres, to the nearest raw, and its end back. Units to
// metres is a divide by UnitsPerMetre, rounded to nearest; metres to units a multiply, exact.
//
// What pmove gets from a trace (the player's box, hull 1's 32 x 32 x 72) or a probe (a point):
//   - against the level: what the traceable gives;
//   - against a body: the exact first contact, backed off by DIST_EPSILON as a hull trace backs
//     off a plane, so the next trace starts clear of it;
//   - started touching something and moving away from it, or along it: not blocked by it (lite's
//     rule). A trace that starts sunk into the level reports the way out as its normal.
// What is water is the level's: Level is anything with
//
//   bool liquid_at(const hop::fixed16 u[3]) const    // u in map units
//
// Integer arithmetic throughout, so the GBA and the PC agree bit for bit.
#pragma once
#include <stdint.h>

#include <hop/lite.h>

#include "pmove.h"

namespace pmove_lite {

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
	return V(to_metres<UnitsPerMetre>(F::from_int(16)), to_metres<UnitsPerMetre>(F::from_int(16)),
	    to_metres<UnitsPerMetre>(F::from_int(pmove::feet_below_origin)));
}

// What a world met, as pmove's trace from a to b (d = b - a): shared by this world and
// pmove_hop.h's, so the two answer alike. what: nothing, the level, or a body. A body's hit
// is backed off to DIST_EPSILON clear of it, along the normal: GoldSrc's rule for a plane.
enum class met { nothing, level, body };
struct counters {
	int traces = 0;
	int body_hits = 0; // traces stopped by a body
	int sunk = 0; // traces that started sunk into the level
};
inline pmove::trace_result result(
    counters & k, met what, F time, F depth, const V & normal, const F a[3], const F b[3], const F d[3]) {
	++k.traces;
	pmove::trace_result tr;
	if (what == met::nothing) {
		pmove::detail::copy(tr.endpos, b);
		return tr;
	}
	const F n[3] = { normal.x, normal.y, normal.z };
	F t = time;
	if (what == met::level) {
		k.sunk += t == F {} && depth > F {};
	} else {
		++k.body_hits;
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

// World: a hop::lite::world made with HasTraceable, whose traceable is the level. Level: what
// answers liquid_at (often the traceable itself). UnitsPerMetre: map units to the metre, 40 by
// default (PmoveConfig's).
//
// pmove_hop.h's world has the same members, so a game swaps one for the other by its type:
//
//   world w; w.attach(sim, level); w.add(player);       // once
//   pmove::tick(player, command, w, config); w.place(player);   // each tick
template <typename World, typename Level, int32_t UnitsPerMetre = 40> struct world : counters {
	using simulator = World;
	World * lite = nullptr;
	const Level * level = nullptr;
	uint8_t self = World::none; // the player's body, left out of its own traces

	// Over lite, the level its traceable. Level must be a hop::lite::traceable<F>; when it
	// isn't, set lite's traceable and level yourself.
	void attach(World * w, Level * l) {
		lite = w;
		level = l;
		lite->set_traceable(l);
	}

	// Hull 1's box, 32 x 32 x 72 units, in metres.
	static hop::lite::collider<F> collider() { return hop::lite::collider<F>::box(hull_half<UnitsPerMetre>()); }

	// The player's body, where p is: static, as pmove moves it. Sets self.
	uint8_t add(const pmove::player & p) {
		self = lite->add_body(collider(), to_metres<UnitsPerMetre>(p.origin), F {}, hop::lite::body_static);
		return self;
	}

	// After a tick: the body where pmove left the player, moving as it moves.
	void place(const pmove::player & p) {
		lite->set_position(self, to_metres<UnitsPerMetre>(p.origin));
		lite->set_velocity(self, to_metres<UnitsPerMetre>(p.velocity));
	}

	pmove::trace_result trace(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::lite::trace_hit<F> hit;
		return finish(lite->trace_solid(hit, collider(), segment(a, d), self), hit, a, b, d);
	}
	pmove::trace_result probe(const F a[3], const F b[3]) {
		const F d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		hop::lite::trace_hit<F> hit;
		return finish(lite->trace_segment(hit, segment(a, d), self), hit, a, b, d);
	}
	bool liquid_at(const F p[3]) const { return level->liquid_at(p); }

private:
	static hop::segment<F> segment(const F a[3], const F d[3]) {
		hop::segment<F> seg;
		seg.origin = to_metres<UnitsPerMetre>(a);
		seg.direction = to_metres<UnitsPerMetre>(d);
		return seg;
	}

	pmove::trace_result finish(
	    uint8_t what, const hop::lite::trace_hit<F> & hit, const F a[3], const F b[3], const F d[3]) {
		const met m = what == World::none ? met::nothing : what == World::traceable_hit ? met::level : met::body;
		return result(*this, m, hit.time, hit.depth, hit.normal, a, b, d);
	}
};

} // namespace pmove_lite
