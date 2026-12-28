// pmove.h on a little level, through pmove_world.h's world over hop::lite and hop::simulator
// alike: a floor, a step a player can climb, a wall it can't, a crate (a body) in its way, and
// water. And its ladders: a climb up a wall, and tests/ladder_cases.csv, which
// addons/pmove/ladder_water.gd must give the same for. Run by src/run_tests.sh, and by CI.
#include <math.h>
#include <stdio.h>

#include <hop/hop.h>
#include <hop/lite.h>

#include "pmove_world.h"

namespace {

using F = hop::fixed16;
using V = hop::vec3<F>;
using lite_t = hop::lite::simulator<F, 4, 1, true>;

constexpr int32_t upm = 40; // map units to the metre
F u(double units) { return pmove::lit(units); }
F m(double units) { return pmove_world::to_metres<upm>(pmove::lit(units)); }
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
		trace_solid(r, hop::rounded_box<F> {}, s);
	}
	void trace_solid(hop::lite::trace_hit<F> & r,
	                 const hop::rounded_box<F> & c,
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

// What differs between the two worlds: only the simulator. The crate is a body either way.
template <typename Sim> struct over {
	using world = pmove_world::world<Sim, level, upm>;
	Sim sim;
	typename Sim::solid_ptr crate;
	void add_crate(F half, const V & at) {
		crate = sim.add_body(hop::rounded_box<F>::box(V(half, half, half)), at, F::from_int(20));
	}
	V crate_at() { return crate->get_position(); }
};
struct over_lite : over<lite_t> {
	static constexpr const char * name = "lite";
};
struct over_hop : over<hop::simulator<F>> {
	static constexpr const char * name = "hop";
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
		check(units(s.p.origin[0]) < units(pmove_world::to_units<upm>(at.x)) - 31.9, "and the player stays clear of it");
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

// Up a ladder on a wall to climb over it, let go, jump off, and be blown off.
template <typename Over> void climbs() {
	pmove::command c; // toward +x, into a ladder whose face looks along -x
	c.on_ladder = true;
	c.ladder_normal[0] = -F::from_int(1);
	c.wish[0] = c.climb[0] = F::from_int(1);
	scene<Over> s;
	s.lvl.add(64, -500, 0, 2000, 500, 200);
	s.start(47, 0, 36);
	auto tick = [&](int n) {
		for (int t = 0; t < n; ++t) {
			pmove::tick(s.p, c, s.w, s.k);
			s.w.place(s.p);
		}
	};
	tick(10);
	check(fabs(units(s.p.origin[2]) - 136) < 0.1 && !s.p.on_ground, "climbs at ladder_speed");
	c.wish[0] = c.climb[0] = F {};
	tick(10);
	check(fabs(units(s.p.origin[2]) - 136) < 0.1, "holds there with no input");
	pmove::player held = s.p;
	c.jump = true;
	tick(1);
	check(units(s.p.origin[0]) < units(held.origin[0]) - 13, "jump pushes off it");
	c.jump = false;
	s.p = held;
	s.p.velocity[0] = u(-420);
	s.k.ladder_knockoff_speed = u(400);
	tick(1);
	check(units(s.p.origin[0]) < units(held.origin[0]) - 20, "past knockoff speed it lets go");
	s.p = held;
	s.p.velocity[0] = F {};
	c.wish[0] = c.climb[0] = -F::from_int(1);
	tick(20);
	check(s.p.on_ground && units(s.p.origin[2]) < 36.1, "backs down it to the floor");
	check(units(s.p.origin[0]) < units(held.origin[0]) - 30, "and walks away");
}

void shared_cases(const char * path) {
	FILE * f = fopen(path, "r");
	check(f != nullptr, "tests/ladder_cases.csv is there");
	if (!f)
		return;
	char line[256];
	int cases = 0, wrong = 0;
	while (fgets(line, sizeof line, f)) {
		double n[3], yaw, pitch, mx, my, v[3];
		int on_floor, jump;
		if (sscanf(line, "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%d,%d,%lf,%lf,%lf", n, n + 1, n + 2, &yaw, &pitch, &mx, &my, &on_floor, &jump, v,
		        v + 1, v + 2) != 12)
			continue;
		yaw *= M_PI / 180, pitch *= M_PI / 180;
		// The table has y up; here z is: x, y, z are its x, -z, y.
		auto turned = [](double x, double y, double z, F out[3]) { out[0] = u(x), out[1] = u(-z), out[2] = u(y); };
		pmove::command c;
		turned(n[0], n[1], n[2], c.ladder_normal);
		turned(-sin(yaw) * cos(pitch) * -my + cos(yaw) * mx, sin(pitch) * -my, -cos(yaw) * cos(pitch) * -my - sin(yaw) * mx, c.climb);
		F got[3], want[3];
		turned(v[0] * upm, v[1] * upm, v[2] * upm, want);
		if (jump)
			pmove::detail::ladder_dismount(c, on_floor, pmove::config {}, got);
		else
			pmove::detail::ladder_velocity(c, on_floor, pmove::config {}, got);
		bool ok = true;
		for (int i = 0; i < 3; ++i)
			ok = ok && fabs(units(got[i]) - units(want[i])) < 0.05; // units a second
		if (!ok && ++wrong <= 5)
			printf("  got %.3f %.3f %.3f, want %.3f %.3f %.3f: %s", units(got[0]), units(got[1]), units(got[2]), units(want[0]), units(want[1]),
			    units(want[2]), line);
		cases++;
	}
	fclose(f);
	check(cases > 200 && !wrong, "climbs as ladder_water.gd does, case by case");
}

// A world that is carry_cases.csv's room: the player's origin is kept in it.
struct room {
	F lo[3], hi[3];
	pmove::trace_result trace(const F a[3], const F b[3]) {
		pmove::trace_result tr;
		double t = 1;
		for (int i = 0; i < 3; ++i) {
			const double d = units(b[i]) - units(a[i]);
			if (d != 0)
				t = fmin(t, fmax(0, (units(d > 0 ? hi[i] : lo[i]) - units(a[i])) / d));
		}
		tr.hit = t < 1;
		for (int i = 0; i < 3; ++i)
			tr.endpos[i] = u(units(a[i]) + (units(b[i]) - units(a[i])) * t);
		return tr;
	}
};

void carry_cases(const char * path) {
	FILE * f = fopen(path, "r");
	check(f != nullptr, "tests/carry_cases.csv is there");
	if (!f)
		return;
	// The table has y up; here z is: x, y, z are its x, -z, y.
	auto turned = [](const double * v, F out[3]) { out[0] = u(v[0] * upm), out[1] = u(-v[2] * upm), out[2] = u(v[1] * upm); };
	const double lo[3] = { -1, 0, 1 }, hi[3] = { 1.5, 2, -2 }; // its z from 1 to -2 is y from there to here
	room w;
	turned(lo, w.lo);
	turned(hi, w.hi);
	char line[256];
	int cases = 0, wrong = 0;
	while (fgets(line, sizeof line, f)) {
		double v[9];
		if (sscanf(line, "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8) != 9)
			continue;
		pmove::player p;
		p.velocity[0] = u(100);
		F by[3], want[3];
		turned(v, p.origin);
		turned(v + 3, by);
		turned(v + 6, want);
		pmove::carry(p, by, w);
		bool ok = p.velocity[0] == u(100);
		for (int i = 0; i < 3; ++i)
			ok = ok && fabs(units(p.origin[i]) - units(want[i])) < 0.02;
		if (!ok && ++wrong <= 5)
			printf("  got %.3f %.3f %.3f, want %.3f %.3f %.3f: %s", units(p.origin[0]), units(p.origin[1]), units(p.origin[2]), units(want[0]),
			    units(want[1]), units(want[2]), line);
		cases++;
	}
	fclose(f);
	check(cases > 50 && !wrong, "is carried as movement.gd's slide_move has it, case by case");
}

} // namespace

int main(int argc, char ** argv) {
	run_all<over_lite>();
	run_all<over_hop>();
	printf("ladders:\n");
	climbs<over_lite>();
	climbs<over_hop>();
	shared_cases(argc > 1 ? argv[1] : "tests/ladder_cases.csv");
	printf("carried:\n");
	carry_cases(argc > 2 ? argv[2] : "tests/carry_cases.csv");
	check(walk_hash<over_lite>() == walk_hash<over_hop>(), "the same walk over the level alone, either way");
	printf("%s\n", failures ? "FAILED" : "all passed");
	return failures != 0;
}
