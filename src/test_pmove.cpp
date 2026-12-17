// pmove.h on a little level, over pmove_lite.h's world and pmove_hop.h's alike: a floor, a step a
// player can climb, a wall it can't, a crate (a body) in its way, and water. Run by
// src/run_tests.sh, and by CI.
#include <stdio.h>

#include "pmove_hop.h"
#include "pmove_lite.h"

namespace {

using F = hop::fixed16;
using V = hop::vec3<F>;
using lite_t = hop::lite::world<F, 4, 1, true>;

constexpr int32_t upm = 40; // map units to the metre
F u(double units) { return pmove::lit(units); }
F m(double units) { return pmove_lite::to_metres<upm>(pmove::lit(units)); }
double units(F x) { return x.raw / 65536.0; }

// Boxes, in metres. A box is swept against them as its centre against each grown by its half
// extents. A start inside one (or on it) reports the shortest way out, unless the move goes along
// it or off it: lite would drop that, and it must not hide what the move meets beyond, as a
// floor stood on would hide a step.
struct level : hop::lite::traceable<F> {
	struct box {
		V lo, hi;
	};
	box boxes[4];
	int count = 0;
	F water = F::from_int(-1000); // map units: below it is water

	void add(double x0, double y0, double z0, double x1, double y1, double z1) { // map units
		boxes[count++] = { V(m(x0), m(y0), m(z0)), V(m(x1), m(y1), m(z1)) };
	}
	bool liquid_at(const F p[3]) const { return p[2] < water; }

	void get_bound(hop::aa_box<F> & r) override {
		r.mins = V(F::from_int(-100), F::from_int(-100), F::from_int(-100));
		r.maxs = V(F::from_int(100), F::from_int(100), F::from_int(100));
	}
	void trace_segment(hop::lite::trace_hit<F> & r, const hop::segment<F> & s) override {
		trace_solid(r, hop::lite::collider<F> {}, s);
	}
	void trace_solid(hop::lite::trace_hit<F> & r,
	                 const hop::lite::collider<F> & c,
	                 const hop::segment<F> & s) override {
		r = hop::lite::trace_hit<F> {};
		const V e(c.half.x + c.radius, c.half.y + c.radius, c.half.z + c.radius);
		for (int k = 0; k < count; ++k) {
			const V lo = boxes[k].lo - e, hi = boxes[k].hi + e;
			hop::lite::trace_hit<F> h;
			if (!sweep(h, lo, hi, s.origin, s.direction))
				continue;
			const V & d = s.direction;
			if (h.time == F {} && d.x * h.normal.x + d.y * h.normal.y + d.z * h.normal.z >= F {})
				continue; // leaving it
			if (!r.hit || h.time < r.time)
				r = h;
		}
	}

	// The point o moving along d against the box [lo, hi].
	static bool sweep(hop::lite::trace_hit<F> & h, const V & lo, const V & hi, const V & o, const V & d) {
		bool inside = true;
		for (int i = 0; i < 3; ++i)
			inside = inside && o[i] >= lo[i] && o[i] <= hi[i];
		if (inside) { // the shortest way out
			F best = F::from_int(1000);
			for (int i = 0; i < 3; ++i) {
				if (hi[i] - o[i] < best) {
					best = hi[i] - o[i];
					h.normal = V {};
					h.normal[i] = F::from_int(1);
				}
				if (o[i] - lo[i] < best) {
					best = o[i] - lo[i];
					h.normal = V {};
					h.normal[i] = -F::from_int(1);
				}
			}
			h.hit = true;
			h.time = F {};
			h.depth = best;
			return true;
		}
		F enter = F {}, leave = F::from_int(1);
		int axis = -1;
		for (int i = 0; i < 3; ++i) {
			const F a = o[i], b = o[i] + d[i];
			if ((a < lo[i] && b < lo[i]) || (a > hi[i] && b > hi[i]))
				return false;
			if (a < lo[i] || a > hi[i]) { // enters through this axis's face
				const F t = ((a < lo[i] ? lo[i] : hi[i]) - a) / d[i];
				if (t > enter || axis < 0) {
					enter = t > enter ? t : enter;
					axis = i;
				}
			}
			if (d[i] != F {}) {
				const F far = d[i] > F {} ? hi[i] : lo[i];
				if ((d[i] > F {} && b > far) || (d[i] < F {} && b < far)) {
					const F t = (far - a) / d[i];
					leave = t < leave ? t : leave;
				}
			}
		}
		if (axis < 0 || enter > leave)
			return false;
		h.hit = true;
		h.time = enter;
		h.normal = V {};
		h.normal[axis] = d[axis] > F {} ? -F::from_int(1) : F::from_int(1);
		return true;
	}
};

int failures = 0;
void check(bool ok, const char * what) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

// What differs between the two worlds: the simulator, and how a crate goes in it.
struct over_lite {
	static constexpr const char * name = "lite";
	using world = pmove_lite::world<lite_t, level, upm>;
	lite_t sim;
	uint8_t crate = lite_t::none;
	void add_crate(F half, const V & at) {
		crate = sim.add_body(hop::lite::collider<F>::box(V(half, half, half)), at, F::from_int(20));
	}
	V crate_at() { return sim.get_position(crate); }
};
struct over_hop {
	static constexpr const char * name = "hop";
	using world = pmove_hop::world<level, upm>;
	hop::simulator<F> sim;
	std::shared_ptr<hop::solid<F>> crate;
	over_hop() { sim.set_gravity(V(F {}, F {}, -F::from_int(10))); }
	void add_crate(F half, const V & at) {
		hop::aa_box<F> b;
		b.mins = V(-half, -half, -half);
		b.maxs = V(half, half, half);
		crate = std::make_shared<hop::solid<F>>();
		crate->add_shape(std::make_shared<hop::shape<F>>(b));
		crate->set_mass(F::from_int(20));
		crate->set_position(at);
		sim.add_solid(crate);
	}
	V crate_at() { return crate->get_position(); }
};

template <typename Over> struct scene : Over {
	level lvl;
	typename Over::world w;
	pmove::player p;
	pmove::config k;

	scene() {
		lvl.add(-2000, -2000, -100, 2000, 2000, 0); // the floor, its top at 0
		w.attach(&this->sim, &lvl);
	}
	void start(double x, double y, double z) {
		p.origin[0] = u(x), p.origin[1] = u(y), p.origin[2] = u(z);
		w.add(p);
	}
	void run(int ticks, double wx, double wy, bool jump = false) {
		pmove::command c;
		c.wish[0] = pmove::lit(wx), c.wish[1] = pmove::lit(wy), c.jump = jump;
		for (int t = 0; t < ticks; ++t) {
			pmove::tick(p, c, w, k);
			w.place(p);
			this->sim.update(k.dt);
		}
	}
};

// Where the player ends up after a walk up the step and back, as raws: equal over both worlds.
template <typename Over> uint64_t walk_hash() {
	scene<Over> s;
	s.lvl.add(64, -500, 0, 2000, 500, 18);
	s.start(0, 0, 36);
	uint64_t h = 1469598103934665603ull;
	for (int t = 0; t < 120; ++t) {
		s.run(1, t < 60 ? 1 : -0.7, t < 90 ? 0.3 : 0, t == 70);
		for (int i = 0; i < 3; ++i)
			h = (h ^ static_cast<uint32_t>(s.p.origin[i].raw)) * 1099511628211ull;
	}
	return h;
}

template <typename Over> void run_all() {
	printf("over %s:\n", Over::name);
	{
		scene<Over> s;
		s.start(0, 0, 100);
		s.run(40, 0, 0);
		check(s.p.on_ground, "falls onto the floor and stands");
		check(units(s.p.origin[2]) > 35.9 && units(s.p.origin[2]) < 36.1, "its feet on the floor");
		s.run(20, 1, 0);
		check(units(s.p.velocity[0]) > 159 && units(s.p.velocity[0]) < 161, "walks at walk_speed");
	}
	{
		scene<Over> s;
		s.lvl.add(64, -500, 0, 2000, 500, 18); // a step
		s.start(0, 0, 36);
		s.run(30, 1, 0);
		check(units(s.p.origin[0]) > 120 && units(s.p.origin[2]) > 53.9, "climbs an 18-unit step");
	}
	{
		scene<Over> s;
		s.lvl.add(64, -500, 0, 2000, 500, 30); // too tall to step
		s.start(0, 0, 36);
		s.run(30, 1, 0);
		check(units(s.p.origin[0]) < 48.1 && units(s.p.origin[0]) > 47, "stops at a 30-unit wall");
		check(s.p.on_ground, "and stays on the floor");
	}
	{
		scene<Over> s;
		s.start(0, 0, 36);
		s.add_crate(m(16), V(m(96), F {}, m(16)));
		s.run(30, 1, 0);
		const V at = s.crate_at();
		check(s.w.body_hits > 0, "the crate stops the player's traces");
		check(units(s.p.origin[0]) < units(pmove_lite::to_units<upm>(at.x)) - 31.9, "and the player stays clear of it");
	}
	{
		scene<Over> s;
		s.lvl.water = u(100); // waist deep and over the head
		s.start(0, 0, 36);
		s.run(2, 0, 0);
		check(s.p.in_water, "swims below the water's level");
		const double z = units(s.p.origin[2]);
		s.run(20, 0, 0, true);
		check(units(s.p.origin[2]) > z + 20, "and swims up with jump held");
	}
}

} // namespace

int main() {
	run_all<over_lite>();
	run_all<over_hop>();
	check(walk_hash<over_lite>() == walk_hash<over_hop>(), "the same walk over the level alone, either way");
	printf("%s\n", failures ? "FAILED" : "all passed");
	return failures != 0;
}
