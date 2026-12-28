// pmove in fixed16 C++: GoldSrc's player move (pm_shared.c's PM_PlayerMove, walking and in the
// air) as addons/pmove/movement.gd has it, for machines without floats: the GBA, where Wanderyn
// and Wizard Wars run it. One tick at a time, bit for bit the same on every machine.
//
// Positions are GoldSrc's: map units, z up (or y, Godot's axes, where PMOVE_UP says 1; the same in
// every file of a program), the origin at the centre of hull 1's 32 x 32 x 72
// box, so the feet are 36 below it and the eye 28 above. Ladders, swimming and the climb out of water
// are ladder_water.gd's; `carry`, for who stands on a mover, is movement.gd's. Leaves out ducking and base velocity.
//
// The move knows nothing of what it walks on: it asks a world (see `tick`). pmove_world.h's is a
// hop simulator (hop::lite's or the full one), whose traceable is the level.
//
// Integer arithmetic throughout, so the GBA and the PC take the same steps bit for bit. Needs
// hop's fixed16 (github.com/alanfischer/hop), header-only.
#pragma once
#include <stdint.h>

#include <hop/fixed16.h>

#ifndef PMOVE_UP
#define PMOVE_UP 2
#endif

namespace pmove {

using F = hop::fixed16;

inline constexpr int up_axis = PMOVE_UP;
inline constexpr int across_axis = 3 - up_axis; // the level axis that isn't x
static_assert(up_axis == 1 || up_axis == 2, "up is y or z");

// A constant written as a number, to the nearest raw.
inline constexpr F lit(double x) {
	return F::from_raw(static_cast<int32_t>(x * 65536 < 0 ? x * 65536 - 0.5 : x * 65536 + 0.5));
}

// The constants, in map units and seconds. Defaults are Half-Life's cvars, as PmoveConfig's
// (movement_config.gd) are in metres: 40 units to the metre.
struct config {
	F max_speed = lit(320); // sv_maxspeed; sprinting, where a game has it
	F walk_speed = lit(160); // +speed's half
	F stop_speed = lit(100);
	F accelerate = lit(10);
	F air_accelerate = lit(10);
	F air_speed_cap = lit(30);
	F friction = lit(4);
	F gravity = lit(800);
	F jump_speed = lit(268.32816); // sqrt(2 * 800 * 45): a 45-unit jump
	F max_velocity = lit(2000);
	F step = lit(18);
	F dt = lit(1.0 / 20); // the tick
	// Swimming, ladder_water.gd's: drag, then acceleration toward the wish.
	F water_speed = lit(200);
	F water_friction = lit(4);
	// The climb out onto a bank: a launch up and toward it, which then flies as a jump does.
	F waterjump_up = lit(340);
	F waterjump_forward = lit(320);
	F waterjump_sink_cutoff = lit(-180); // no launch while plunging in
	F waterjump_reach = lit(36); // how far ahead to look for the bank
	F waterjump_low = lit(36); // above the feet: a bank must block here...
	F waterjump_high = lit(72); // ...and not here, or it is a wall
	int waterjump_ticks = 12; // 0.6 s
	// Ladders, ladder_water.gd's.
	F ladder_speed = lit(200);
	F ladder_jump = lit(270); // jumping off, away from it
	F ladder_knockoff_speed = F::from_raw(INT32_MAX); // past this it lets go, for a blast; GoldSrc has none
};

inline constexpr int eye_above_origin = 28; // GoldSrc's view offset: the eye 64 above the floor
inline constexpr int feet_below_origin = 36;

struct player {
	F origin[3] = {};
	F velocity[3] = {};
	bool on_ground = false;
	bool jump_held = false;
	bool in_water = false; // waist deep, GoldSrc's waterlevel 2: swimming
	int waterjump_ticks = 0; // counting down while a climb out is in flight
};

// One tick's input. wish is the horizontal direction to move in, unit length or zero.
struct command {
	F wish[2] = {}; // across the ground: x, then across_axis's
	bool jump = false;
	bool sprint = false;
	// What counts as a ladder is the game's to say, each tick, as with ladder_water.gd's Driver: whether
	// the player is on one, and the way its face looks (zero: it has none, and the player goes where
	// climb points). climb is wish as the eye looks, so with its pitch, unit length or zero.
	bool on_ladder = false;
	F ladder_normal[3] = {};
	F climb[3] = {};
};

// What a trace gives: where the move stopped, as a fraction of it and as a point, and if it was
// stopped, the normal of what stopped it. A miss leaves the normal zero, as GoldSrc's does.
struct trace_result {
	bool hit = false;
	F fraction = F::from_int(1);
	F endpos[3] = {};
	F normal[3] = {};
};

// The move takes any world with these, in map units:
//
//   trace_result trace(const F a[3], const F b[3])     the player's box from a to b
//   trace_result probe(const F a[3], const F b[3])     a point from a to b
//   bool liquid_at(const F p[3])                       is p in water (or slime, or lava)?
//
// A trace that starts touching something and moves along it or away is not stopped by it, and
// one that starts sunk into something and moves further in stops at once, its normal the way out:
// hop::lite's rules. So the player is never stuck, where GoldSrc's allsolid stopped it dead.
// pmove_world.h's world is one: the level and its bodies, in either of hop's simulators.

namespace detail {

// a.b with b at most unit length. Two velocities need dot_wide: 182 units/s squared is past
// fixed16's range.
inline F dot(const F a[3], const F b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline int64_t dot_wide(const F a[3], const F b[3]) {
	return static_cast<int64_t>(a[0].raw) * b[0].raw + static_cast<int64_t>(a[1].raw) * b[1].raw +
	       static_cast<int64_t>(a[2].raw) * b[2].raw;
}
// |v|, squared at 64 bits: a Q16.16 square overflows past 181 units. floor(sqrt) of a Q32.32
// is the Q16.16 root, a bit pair at a time.
inline F length(const F v[3]) {
	uint64_t len2 = 0;
	for (int i = 0; i < 3; ++i)
		len2 += static_cast<uint64_t>(static_cast<int64_t>(v[i].raw) * v[i].raw);
	uint64_t root = 0, bit = uint64_t(1) << 62;
	while (bit > len2)
		bit >>= 2;
	while (bit != 0) {
		if (len2 >= root + bit) {
			len2 -= root + bit;
			root = (root >> 1) + bit;
		} else {
			root >>= 1;
		}
		bit >>= 2;
	}
	return F::from_raw(root > INT32_MAX ? INT32_MAX : static_cast<int32_t>(root));
}
inline void copy(F d[3], const F s[3]) {
	d[0] = s[0];
	d[1] = s[1];
	d[2] = s[2];
}

// pm_shared.c's PM_ClipVelocity: out is in with its part into the plane taken off.
inline void clip_velocity(const F in[3], const F normal[3], F out[3]) {
	const F stop = lit(0.1);
	const F backoff = dot(in, normal);
	for (int i = 0; i < 3; ++i) {
		out[i] = in[i] - normal[i] * backoff;
		if (out[i] > -stop && out[i] < stop)
			out[i] = F {};
	}
}

// PM_CatagorizePosition: on the ground if a 2-unit drop lands on a walkable plane, and then
// down on it.
template <typename W> inline void categorize(player & p, W & w) {
	if (p.velocity[up_axis] > lit(180)) {
		p.on_ground = false;
		return;
	}
	F below[3];
	copy(below, p.origin);
	below[up_axis] = below[up_axis] - lit(2);
	const trace_result tr = w.trace(p.origin, below);
	p.on_ground = tr.normal[up_axis] >= lit(0.7);
	if (p.on_ground)
		copy(p.origin, tr.endpos);
}

// PM_Friction, without the edge check.
inline void friction(player & p, const config & k) {
	const F speed = length(p.velocity);
	if (speed < lit(0.1))
		return;
	const F control = speed < k.stop_speed ? k.stop_speed : speed;
	F fresh = speed - control * k.friction * k.dt;
	if (fresh < F {})
		fresh = F {};
	const F scale = fresh / speed;
	for (F & v : p.velocity)
		v = v * scale;
}

// PM_Accelerate and PM_AirAccelerate: toward wish at up to `cap`, by accel * wish_speed * dt.
inline void accelerate(player & p, const command & c, F wish_speed, F cap, F accel, const config & k) {
	if (wish_speed == F {})
		return;
	const F current = p.velocity[0] * c.wish[0] + p.velocity[across_axis] * c.wish[1];
	const F add = (wish_speed < cap ? wish_speed : cap) - current;
	if (add <= F {})
		return;
	F speed = accel * wish_speed * k.dt;
	if (speed > add)
		speed = add;
	p.velocity[0] += speed * c.wish[0];
	p.velocity[across_axis] += speed * c.wish[1];
}

// PM_FlyMove: move along velocity for dt, sliding along up to four surfaces.
template <typename W> inline void fly_move(player & p, W & w, const config & k) {
	constexpr int max_planes = 5;
	F planes[max_planes][3];
	int count = 0;
	F primal[3], original[3];
	copy(primal, p.velocity);
	copy(original, p.velocity);
	F time_left = k.dt;
	for (int bump = 0; bump < 4; ++bump) {
		if (p.velocity[0] == F {} && p.velocity[1] == F {} && p.velocity[2] == F {})
			break;
		F end[3];
		for (int i = 0; i < 3; ++i)
			end[i] = p.origin[i] + time_left * p.velocity[i];
		const trace_result tr = w.trace(p.origin, end);
		if (tr.fraction > F {}) {
			copy(p.origin, tr.endpos);
			copy(original, p.velocity);
			count = 0;
		}
		if (!tr.hit)
			break;
		time_left = time_left - time_left * tr.fraction;
		if (count >= max_planes) {
			p.velocity[0] = p.velocity[1] = p.velocity[2] = F {};
			break;
		}
		copy(planes[count++], tr.normal);
		// Slide along a plane the result leaves every other plane behind...
		int i = 0;
		for (; i < count; ++i) {
			clip_velocity(original, planes[i], p.velocity);
			int j = 0;
			for (; j < count; ++j)
				if (j != i && dot(p.velocity, planes[j]) < F {})
					break;
			if (j == count)
				break;
		}
		if (i == count) { // ...or along the crease of two, or stop in a corner.
			if (count != 2) {
				p.velocity[0] = p.velocity[1] = p.velocity[2] = F {};
				break;
			}
			const F * a = planes[0];
			const F * b = planes[1];
			const F dir[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
			const F d = dot(dir, p.velocity);
			for (int n = 0; n < 3; ++n)
				p.velocity[n] = dir[n] * d;
		}
		// Turned back against where it set out: stop, so it doesn't jitter in a corner.
		if (dot_wide(p.velocity, primal) <= 0) {
			p.velocity[0] = p.velocity[1] = p.velocity[2] = F {};
			break;
		}
	}
}

// PM_WalkMove: straight there if nothing is in the way; else slide, and also try the same
// slide from a step up, and keep whichever went further.
template <typename W> inline void walk_move(player & p, W & w, const config & k) {
	p.velocity[up_axis] = F {};
	F dest[3];
	copy(dest, p.origin);
	dest[0] = dest[0] + p.velocity[0] * k.dt;
	dest[across_axis] = dest[across_axis] + p.velocity[across_axis] * k.dt;
	trace_result tr = w.trace(p.origin, dest);
	if (!tr.hit) {
		copy(p.origin, tr.endpos);
		return;
	}
	F start[3], start_velocity[3];
	copy(start, p.origin);
	copy(start_velocity, p.velocity);

	fly_move(p, w, k); // the slide along the floor
	F down[3], down_velocity[3];
	copy(down, p.origin);
	copy(down_velocity, p.velocity);

	copy(p.origin, start); // the slide from a step up, then back down onto the floor
	copy(p.velocity, start_velocity);
	copy(dest, p.origin);
	dest[up_axis] = dest[up_axis] + k.step;
	tr = w.trace(p.origin, dest);
	copy(p.origin, tr.endpos);
	fly_move(p, w, k);
	copy(dest, p.origin);
	dest[up_axis] = dest[up_axis] - k.step;
	tr = w.trace(p.origin, dest);
	// Landing on nothing, or on a slope too steep to stand on, isn't a step. (A miss leaves
	// the normal zero.)
	bool use_down = tr.normal[up_axis] < lit(0.7);
	if (!use_down) {
		copy(p.origin, tr.endpos);
		const F dx = down[0] - start[0], dy = down[across_axis] - start[across_axis];
		const F ux = p.origin[0] - start[0], uy = p.origin[across_axis] - start[across_axis];
		use_down = dx * dx + dy * dy > ux * ux + uy * uy;
	}
	if (use_down) {
		copy(p.origin, down);
		copy(p.velocity, down_velocity);
	} else {
		p.velocity[up_axis] = down_velocity[up_axis];
	}
}

// movement.gd's step_down: GoldSrc lets a player walking down stairs or a ramp fall off each
// step; pmove keeps them on the ground if it is within a step below.
template <typename W> inline bool step_down(player & p, W & w, const config & k) {
	F below[3];
	copy(below, p.origin);
	below[up_axis] = below[up_axis] - k.step - lit(1.0 / 64);
	const trace_result tr = w.trace(p.origin, below);
	if (tr.normal[up_axis] < lit(0.7))
		return false;
	copy(p.origin, tr.endpos);
	p.velocity[up_axis] = F {};
	return true;
}

inline void cross(const F a[3], const F b[3], F out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

// ladder_water.gd's ladder_velocity: what of the wish goes into the ladder's face climbs it, what
// comes out of it descends, and the rest goes along it. No wish holds the player there.
inline void ladder_velocity(const command & c, bool on_ground, const config & k, F out[3]) {
	F wish[3];
	for (int i = 0; i < 3; ++i)
		wish[i] = c.climb[i] * k.ladder_speed;
	copy(out, wish);
	const F * n = c.ladder_normal;
	F up[3] = {}, across[3];
	up[up_axis] = F::from_int(1);
	cross(up, n, across);
	const F size = length(across);
	if (size < lit(0.0316)) // no face, or one that looks straight up or down
		return;
	for (F & v : across)
		v = v / size;
	F climbing[3]; // up the face
	cross(n, across, climbing);
	const F away = dot(wish, n);
	for (int i = 0; i < 3; ++i) {
		out[i] = wish[i] - n[i] * away - climbing[i] * away;
		if (on_ground && away > F {}) // at its foot, backing off walks away
			out[i] += n[i] * k.ladder_speed;
	}
}

// ladder_water.gd's ladder_dismount_velocity: off it, with a jump's rise from the floor.
inline void ladder_dismount(const command & c, bool on_ground, const config & k, F out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = c.ladder_normal[i] * k.ladder_jump;
	if (on_ground)
		out[up_axis] = k.jump_speed;
}

// ladder_water.gd's water_velocity: drag, then acceleration toward the wish at the swim speed, up
// as well with jump held.
inline void swim(player & p, const command & c, const config & k) {
	F drag = F::from_int(1) - k.water_friction * k.dt;
	if (drag < F {})
		drag = F {};
	for (F & v : p.velocity)
		v = v * drag;
	F wish[3];
	wish[0] = c.wish[0] * k.water_speed;
	wish[across_axis] = c.wish[1] * k.water_speed;
	wish[up_axis] = c.jump ? k.water_speed : F {};
	const F wish_speed = length(wish);
	if (wish_speed == F {})
		return;
	const F dir[3] = { wish[0] / wish_speed, wish[1] / wish_speed, wish[2] / wish_speed };
	const F add = wish_speed - dot(p.velocity, dir);
	if (add <= F {})
		return;
	F speed = k.accelerate * k.dt * wish_speed;
	if (speed > add)
		speed = add;
	for (int i = 0; i < 3; ++i)
		p.velocity[i] += speed * dir[i];
}

// ladder_water.gd's water_jump: swimming into a bank whose lip is below head height, launch over it.
template <typename W> inline bool water_jump(player & p, const command & c, W & w, const config & k) {
	if ((c.wish[0] == F {} && c.wish[1] == F {}) || p.velocity[up_axis] < k.waterjump_sink_cutoff)
		return false;
	const F feet = p.origin[up_axis] - F::from_int(feet_below_origin);
	F a[3], b[3];
	copy(a, p.origin);
	a[up_axis] = feet + k.waterjump_low;
	copy(b, a);
	b[0] = b[0] + c.wish[0] * k.waterjump_reach;
	b[across_axis] = b[across_axis] + c.wish[1] * k.waterjump_reach;
	if (!w.probe(a, b).hit)
		return false;
	a[up_axis] = b[up_axis] = feet + k.waterjump_high;
	if (w.probe(a, b).hit)
		return false;
	p.velocity[0] = c.wish[0] * k.waterjump_forward;
	p.velocity[across_axis] = c.wish[1] * k.waterjump_forward;
	p.velocity[up_axis] = k.waterjump_up;
	return true;
}

} // namespace detail

// movement.gd's slide_move: moves a player by what it stands on, or by what runs into it, as far as nothing is in the way. Up
// or down first, then across, each its own, so that a wall it leans on doesn't keep it from being lifted. Its
// velocity is its own and stays.
template <typename W> inline void carry(player & p, const F by[3], W & w) {
	for (const bool upright : { true, false }) {
		F to[3];
		bool any = false;
		for (int i = 0; i < 3; ++i) {
			const F d = (i == up_axis) == upright ? by[i] : F {};
			to[i] = p.origin[i] + d;
			any = any || d != F {};
		}
		if (any)
			detail::copy(p.origin, w.trace(p.origin, to).endpos);
	}
}

// One tick: PM_PlayerMove for a walking player, in movement.gd's order (gravity before the
// move, and the step down after a walk).
template <typename W> inline void tick(player & p, const command & c, W & w, const config & k) {
	using namespace detail;
	// On a ladder the last tick's ground stands: a slow climb off the floor isn't pulled back to it.
	const bool climbing = c.on_ladder && length(p.velocity) < k.ladder_knockoff_speed;
	if (!climbing)
		categorize(p, w);
	p.in_water = w.liquid_at(p.origin);
	if (p.waterjump_ticks > 0)
		p.waterjump_ticks = p.on_ground ? 0 : p.waterjump_ticks - 1;
	if (climbing) { // ladder_water.gd's velocity override, before water's: no gravity
		F v[3];
		if (c.jump)
			ladder_dismount(c, p.on_ground, k, v);
		else
			ladder_velocity(c, p.on_ground, k, v);
		copy(p.velocity, v);
		fly_move(p, w, k);
		if (p.velocity[up_axis] > F {})
			p.on_ground = false;
		else
			categorize(p, w);
		p.jump_held = p.jump_held && c.jump; // as a swim: it releases jump but never latches it
		return;
	}
	if (p.in_water && p.waterjump_ticks == 0) { // ladder_water.gd's velocity override: no gravity
		if (water_jump(p, c, w, k))
			p.waterjump_ticks = k.waterjump_ticks;
		else
			swim(p, c, k);
		fly_move(p, w, k);
		categorize(p, w);
		p.jump_held = p.jump_held && c.jump; // a swim releases jump but never latches it
		return;
	}
	// A climb out in flight moves as a jump does, but neither jumps again nor latches jump.
	const bool climbing_out = p.in_water;
	const bool moving = c.wish[0] != F {} || c.wish[1] != F {};
	const F wish_speed = moving ? (c.sprint ? k.max_speed : k.walk_speed) : F {};
	bool walking = false;
	if (p.on_ground) {
		if (c.jump && !p.jump_held && !climbing_out) {
			p.velocity[up_axis] = k.jump_speed;
			p.on_ground = false;
			accelerate(p, c, wish_speed, k.air_speed_cap, k.air_accelerate, k);
		} else {
			p.velocity[up_axis] = F {};
			friction(p, k);
			accelerate(p, c, wish_speed, wish_speed, k.accelerate, k);
			walking = true;
		}
	} else {
		p.velocity[up_axis] = p.velocity[up_axis] - k.gravity * k.dt;
		accelerate(p, c, wish_speed, k.air_speed_cap, k.air_accelerate, k);
	}
	for (F & v : p.velocity) {
		if (v > k.max_velocity)
			v = k.max_velocity;
		if (v < -k.max_velocity)
			v = -k.max_velocity;
	}
	if (walking)
		walk_move(p, w, k);
	else
		fly_move(p, w, k);
	categorize(p, w);
	if (walking && !p.on_ground)
		p.on_ground = step_down(p, w, k);
	if (p.on_ground)
		p.velocity[up_axis] = F {};
	if (!climbing_out)
		p.jump_held = c.jump;
}

} // namespace pmove
