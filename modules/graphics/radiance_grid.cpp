#include "radiance_grid.h"
#include "coverage_samples.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "servers/rendering/renderer_rd/environment/radiance_binding.h"
#include "servers/rendering/rendering_server.h"

static float largest(const Vector3 &v) {
	return v[v.max_axis_index()];
}

static bool valid_rgb(const Color &p_color) {
	return Vector3(p_color.r, p_color.g, p_color.b).is_finite();
}

void RadianceGrid::_bind_methods() {
	ClassDB::bind_static_method("RadianceGrid", D_METHOD("bake_transmission", "faces", "coverage"), &RadianceGrid::bake_transmission);
	ClassDB::bind_static_method("RadianceGrid", D_METHOD("voxelize", "centre", "spacing", "width", "geometry", "transmission"), &RadianceGrid::voxelize, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("trace", "sun_direction", "sun_energy", "sky_energy", "lights"), &RadianceGrid::trace);
	ClassDB::bind_method(D_METHOD("publish", "environment", "origin", "result", "from", "share"), &RadianceGrid::publish, DEFVAL(Ref<RadianceGrid>()), DEFVAL(1.0f));
	ClassDB::bind_method(D_METHOD("rebase", "origin"), &RadianceGrid::rebase);
	ClassDB::bind_method(D_METHOD("detach"), &RadianceGrid::detach);
}

// Project onto the dominant plane. A sample on a diagonal belongs to
// either triangle. Consistent cell centres keep shared tile edges closed.
void RadianceGrid::triangle(Vector3 a, Vector3 b, Vector3 c, const Vector3 &p_albedo) {
	Vector3 lo = a.min(b).min(c);
	Vector3 hi = a.max(b).max(c);
	if (lo.x >= stride || lo.y >= levels || lo.z >= stride || hi.x < 0 || hi.y < 0 || hi.z < 0) {
		return;
	}
	const Vector3 ab = b - a;
	const Vector3 ac = c - a;
	const Vector3 n = ab.cross(ac);
	const int w = n.abs().max_axis_index();
	if (Math::abs(n[w]) < 0.00001f) {
		return;
	}
	const int u = (w + 1) % 3;
	const int v = (w + 2) % 3;
	const Vector3 normal = n.normalized();
	const float inv = 1.0f / n[w];
	const Vector3 limit(stride - 1, levels - 1, stride - 1);
	lo = lo.max(Vector3());
	hi = hi.min(limit);
	Vector3i pt;
	for (pt[v] = int(lo[v]); pt[v] <= int(hi[v]); pt[v]++) {
		for (pt[u] = int(lo[u]); pt[u] <= int(hi[u]); pt[u]++) {
			float du = (pt[u] + 0.5f) - a[u];
			float dv = (pt[v] + 0.5f) - a[v];
			float s = (du * ac[v] - dv * ac[u]) * inv;
			float t = (dv * ab[u] - du * ab[v]) * inv;
			if (s < -0.0001f || t < -0.0001f || s + t > 1.0001f) {
				continue;
			}
			pt[w] = int(Math::floor(a[w] + s * ab[w] + t * ac[w]));
			if (inside(pt.x, pt.y, pt.z)) {
				int &id = volume[index(pt.x, pt.y, pt.z)];
				if (!id) {
					id = surfaces.size();
					surfaces.push_back(Cell());
				}
				surfaces[id] = { p_albedo, normal };
			}
		}
	}
}

// The field contains either a positive opaque surface index, zero for
// air, or negative optical depth in 1/4096 units per axial cell. It
// remains one integer per cell and an opaque wall always wins.
static constexpr int DEPTH_UNITS = 4096;
static constexpr int DEPTH_LIMIT = 8 * DEPTH_UNITS;
static float transmittance(int p_depth, const Vector3 &p_step) {
	return p_depth ? Math::exp(-float(p_depth) * p_step.length() / DEPTH_UNITS) : 1.0f;
}

PackedVector4Array RadianceGrid::bake_transmission(const PackedVector3Array &p_faces, float p_coverage) {
	ERR_FAIL_COND_V(p_faces.is_empty() || p_faces.size() % 3 || !(p_coverage > 0 && p_coverage <= 1), {});
	Vector3 low = p_faces[0], high = low;
	const Vector3 *faces = p_faces.ptr();
	for (int i = 0; i < p_faces.size(); ++i) {
		ERR_FAIL_COND_V(!faces[i].is_finite(), {});
		low = low.min(faces[i]);
		high = high.max(faces[i]);
	}
	// At most 128 cells along the longest axis. The model is built once
	// on CPU and shared at every placement, including both stereo eyes.
	const float size = MAX(0.25f, largest(high - low) / 128.0f);
	ERR_FAIL_COND_V(!Math::is_finite(size), {});
	const Vector3i dims = Vector3i((high - low) / size) + Vector3i(2, 2, 2);
	LocalVector<float> depth;
	depth.resize(dims.x * dims.y * dims.z);
	memset(depth.ptr(), 0, depth.size() * sizeof(float));
	for (int i = 0; i < p_faces.size(); i += 3) {
		const Vector3 a = (faces[i] - low) / size;
		const Vector3 ab = (faces[i + 1] - faces[i]) / size;
		const Vector3 ac = (faces[i + 2] - faces[i]) / size;
		distribute_card_area(a, ab, ac, p_coverage, [&](const Vector3 &p, float tau) {
			depth[int(p.x) + dims.x * (int(p.z) + dims.z * int(p.y))] += tau;
		});
	}
	PackedVector4Array samples;
	for (uint32_t i = 0; i < depth.size(); ++i) {
		if (depth[i] <= 0) {
			continue;
		}
		const Vector3 centre = low + Vector3(i % dims.x + 0.5f, i / (dims.x * dims.z) + 0.5f, (i / dims.x) % dims.z + 0.5f) * size;
		samples.push_back(Vector4(centre.x, centre.y, centre.z, depth[i] * size * size));
	}
	return samples;
}

void RadianceGrid::stamp(const PackedVector4Array &p_samples, const Transform3D &p_pose, float p_density) {
	if (!p_pose.is_finite() || !(p_density > 0 && p_density <= 1)) {
		return;
	}
	const float area = Math::pow(Math::abs(p_pose.basis.determinant()), 2.0f / 3.0f);
	const float weight = p_density * DEPTH_UNITS * area / (voxel * voxel);
	if (!Math::is_finite(weight)) {
		return;
	}
	const Vector4 *points = p_samples.ptr();
	for (int i = 0; i < p_samples.size(); ++i) {
		const Vector4 &p = points[i];
		const Vector3 at = (p_pose.xform(Vector3(p.x, p.y, p.z)) - corner) / voxel;
		if (!(at.x >= 0 && at.x < stride && at.y >= 0 && at.y < levels && at.z >= 0 && at.z < stride && p.w > 0)) {
			continue;
		}
		int &cell = volume[index(int(at.x), int(at.y), int(at.z))];
		if (cell <= 0) {
			const float tau = MIN(float(DEPTH_LIMIT), float(p.w) * weight);
			cell = MAX(-DEPTH_LIMIT, cell - int(tau + 0.5f));
		}
	}
}

Ref<RadianceGrid> RadianceGrid::voxelize(const Vector3 &p_centre, float p_spacing, int p_width, const Array &p_geometry, const Array &p_transmission) {
	ERR_FAIL_COND_V(!p_centre.is_finite() || !Math::is_finite(p_spacing) || p_spacing < 0.1f || p_spacing > 100.0f, {});
	ERR_FAIL_COND_V(p_width < 8 || p_width > 48 || p_width % 2 != 0, {});
	Ref<RadianceGrid> field;
	field.instantiate();
	field->centre = p_centre;
	field->voxel = p_spacing * 0.5f;
	field->width = p_width;
	field->height = p_width >= 32 ? 12 : 10;
	// A ray along a street can reach the opposite facade even where
	// overhead concrete blocks most of the sky. Reserve the extra border
	// only for the directional field. The inner probe texture is unchanged.
	const int border = field->reach();
	field->stride = p_width * 2 + 2 * border;
	field->levels = BASE + field->height * 2 + MAX_STEPS;
	field->corner = p_centre - field->voxel * Vector3(p_width + border, field->height + BASE, p_width + border);
	field->volume.resize(field->stride * field->stride * field->levels);
	memset(field->volume.ptr(), 0, field->volume.size() * sizeof(int32_t));
	field->surfaces.push_back(Cell()); // empty
	for (int i = 0; i < p_geometry.size(); i++) {
		const Array part = p_geometry[i];
		ERR_FAIL_COND_V(part.size() != 2, {});
		const PackedVector3Array vertices = part[0];
		ERR_FAIL_COND_V(vertices.size() % 3 != 0, {});
		PackedByteArray encoded;
		Vector3 colour;
		if (part[1].get_type() == Variant::PACKED_BYTE_ARRAY) {
			encoded = part[1];
			ERR_FAIL_COND_V(encoded.size() != vertices.size(), {});
		} else {
			ERR_FAIL_COND_V(part[1].get_type() != Variant::COLOR, {});
			const Color tint = part[1];
			ERR_FAIL_COND_V(!valid_rgb(tint), {});
			colour = Vector3(tint.r, tint.g, tint.b).clamp(Vector3(), Vector3(1, 1, 1));
		}
		const uint8_t *rgb = encoded.ptr();
		// Wall faces sharing a facade generally have the same colour.
		uint32_t last = 0xffffffff;
		const Vector3 *p = vertices.ptr();
		for (int j = 0; j < vertices.size(); j += 3) {
			if (p[j].is_finite() && p[j + 1].is_finite() && p[j + 2].is_finite()) {
				if (rgb) {
					const uint32_t key = (rgb[j] << 16) | (rgb[j + 1] << 8) | rgb[j + 2];
					if (key != last) {
						const Color tint = Color::hex((key << 8) | 255).srgb_to_linear();
						colour = Vector3(tint.r, tint.g, tint.b);
						last = key;
					}
				}
				field->triangle((p[j] - field->corner) / field->voxel, (p[j + 1] - field->corner) / field->voxel, (p[j + 2] - field->corner) / field->voxel, colour);
			}
		}
	}
	for (int i = 0; i < p_transmission.size(); ++i) {
		const Array batch = p_transmission[i];
		ERR_FAIL_COND_V(batch.size() != 3 || batch[0].get_type() != Variant::PACKED_VECTOR4_ARRAY || batch[1].get_type() != Variant::ARRAY, {});
		const PackedVector4Array samples = batch[0];
		const Array poses = batch[1];
		const float density = batch[2];
		for (int j = 0; j < poses.size(); ++j) {
			ERR_FAIL_COND_V(poses[j].get_type() != Variant::TRANSFORM3D, {});
			field->stamp(samples, poses[j], density);
		}
	}
	return field;
}

float RadianceGrid::visibility(Vector3 from, Vector3 dir, int steps) const {
	int depth = 0;
	for (int i = 0; i < steps; i++) {
		from += dir;
		if (!inside(int(from.x), int(from.y), int(from.z))) {
			break;
		}
		const int id = volume[index(int(from.x), int(from.y), int(from.z))];
		if (id > 0) {
			return 0;
		}
		depth -= id;
	}
	return transmittance(depth, dir);
}

PackedByteArray RadianceGrid::trace(const Vector3 &p_sun, const Color &p_energy, const Color &p_sky, const PackedFloat32Array &p_lights) const {
	ERR_FAIL_COND_V(!width || p_lights.size() % 11 || !p_sun.is_finite() || !valid_rgb(p_energy) || !valid_rgb(p_sky), {});
	const Vector3 sun = p_sun.normalized();
	const Vector3 step = sun / MAX(0.01f, largest(sun.abs()));
	const Vector3 energy(p_energy.r, p_energy.g, p_energy.b);
	const Vector3 sky(p_sky.r, p_sky.g, p_sky.b);
	const bool sunlit = sun.y > 0 && energy.length_squared() > 0.0001f;
	LocalVector<Vector3> artificial;
	artificial.resize(surfaces.size() * 2);
	const float *lights = p_lights.ptr();
	// Lights illuminate actual receivers. The probe only gets what the
	// receiver reflects. Never splat a source into empty space.
	for (int i = 0; i < p_lights.size(); i += 11) {
		const float *l = lights + i;
		Vector3 pos = (Vector3(l[0], l[1], l[2]) - corner) / voxel;
		Vector3 flux(l[3], l[4], l[5]);
		Vector3 axis(l[7], l[8], l[9]);
		if (!pos.is_finite() || !flux.is_finite() || !axis.is_finite() || !Math::is_finite(l[6]) || !Math::is_finite(l[10])) {
			continue;
		}
		float radius = MIN(12.0f, l[6] / voxel);
		if (radius <= 0.0f || pos[pos.min_axis_index()] < -radius || pos.x >= stride + radius || pos.z >= stride + radius || pos.y >= levels + radius) {
			continue;
		}
		for (int y = MAX(0, int(pos.y - radius)); y <= MIN(levels - 1, int(pos.y + radius)); y++) {
			for (int z = MAX(0, int(pos.z - radius)); z <= MIN(stride - 1, int(pos.z + radius)); z++) {
				for (int x = MAX(0, int(pos.x - radius)); x <= MIN(stride - 1, int(pos.x + radius)); x++) {
					const int id = volume[index(x, y, z)];
					if (id <= 0) {
						continue;
					}
					const Vector3 d = Vector3(x + 0.5f, y + 0.5f, z + 0.5f) - pos;
					const float d2 = d.length_squared();
					if (d2 >= radius * radius || d2 < 0.001f) {
						continue;
					}
					Vector3 ray = d / Math::sqrt(d2);
					float cone = l[10] < 0 ? 1.0f : CLAMP((axis.dot(ray) - l[10]) / MAX(0.01f, 1.0f - l[10]), 0.0f, 1.0f);
					int steps = int(largest(d.abs()));
					if (cone && steps > 1) {
						cone *= visibility(pos, d / steps, steps - 1);
					}
					if (!cone) {
						continue;
					}
					const float fall = (1.0f - d2 / (radius * radius)) * cone;
					artificial[id * 2 + int(ray.dot(surfaces[id].normal) > 0)] += flux * (fall * fall * Math::abs(ray.dot(surfaces[id].normal)) / (1.0f + 0.36f * d2 * voxel * voxel));
				}
			}
		}
	}

	// Radiance from a cell depends on which side was hit. Trace the
	// shadow ray only once per visible side, including offscreen casters.
	struct Return {
		Vector3 direct;
		Vector3 diffuse;
		bool lit = false;
		bool scattered = false;
	};
	LocalVector<Return> lit;
	lit.resize(surfaces.size() * 2);
	const auto position = [this](int k) {
		return Vector3(k % stride + 0.5f, k / (stride * stride) + 0.5f, (k / stride) % stride + 0.5f);
	};
	// Integrate the visible sky once per receiver side. Fix the azimuths
	// in world space so moving the grid or changing eyes cannot rotate the
	// shadow of a canopy. A small diffuse floor covers untraced bounces.
	const bool skylit = sky.length_squared() > 0.000001f;
	const auto sky_access = [&](const Vector3 &origin, const Vector3 &normal) {
		float total = 0.0f;
		float visible = 0.0f;
		const Vector3 a(0.92f, 0, 0.38f);
		const Vector3 b(-0.38f, 0, 0.92f);
		const Vector3 up(0, 1, 0);
		for (const Vector3 &ray : { up + a, up - a, up + b, up - b }) {
			const float weight = normal.dot(ray);
			if (weight > 0.0f) {
				total += weight;
				visible += weight * visibility(origin, ray, 16);
			}
		}
		return 0.08f + 0.92f * visible / MAX(total, 0.001f);
	};
	const auto direct_at = [&](int k, int face, Vector3 n) -> const Vector3 & {
		Return &value = lit[face];
		if (!value.lit) {
			const Vector3 origin = position(k) + n * 0.58f;
			Vector3 direct = artificial[face];
			if (skylit) {
				direct += sky * ((0.33f + 0.30f * n.y) * sky_access(origin, n));
			}
			const float facing = n.dot(sun);
			if (sunlit && facing > 0) {
				direct += energy * (facing * visibility(origin, step, 30));
			}
			value.direct = direct * surfaces[face / 2].albedo;
			value.lit = true;
		}
		return value.direct;
	};
	// One extra diffuse transfer on larger fields. Sample only first
	// returns, so the result is independent of probe traversal order.
	const auto scatter = [&](int k, const Vector3 &n) {
		const Vector3 tangent = n.cross(Math::abs(n.y) < 0.8f ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
		const Vector3 bitangent = n.cross(tangent);
		const Vector3 origin = position(k) + n * 0.58f;
		Vector3 sum;
		// A cosine hemisphere projects to a uniform disk. Include
		// shallow rays on the outer ring. The ceiling over a road sees
		// sunlit masonry and asphalt to the sides of the deck there.
		const Vector3 a = (tangent + bitangent) * 0.66666667f;
		const Vector3 b = (tangent - bitangent) * 0.66666667f;
		for (const Vector3 &d : { n, n * 0.8f + tangent * 0.6f, n * 0.8f - tangent * 0.6f,
					 n * 0.8f + bitangent * 0.6f, n * 0.8f - bitangent * 0.6f,
					 n / 3 + a, n / 3 - a, n / 3 + b, n / 3 - b }) {
			const Vector3 delta = d / largest(d.abs());
			Vector3 at = origin;
			int depth = 0;
			for (int j = 0; j < MAX_STEPS; j++) {
				at += delta;
				if (!inside(int(at.x), int(at.y), int(at.z))) {
					break;
				}
				const int other = index(int(at.x), int(at.y), int(at.z));
				const int id = volume[other];
				if (id < 0) {
					depth -= id;
				} else if (id > 0) {
					const Vector3 normal = surfaces[id].normal;
					const bool reverse = normal.dot(d) > 0;
					sum += direct_at(other, id * 2 + int(reverse), reverse ? -normal : normal) * transmittance(depth, delta);
					break;
				}
			}
		}
		return sum / 9.0f;
	};
	// The small field samples a cosine hemisphere on each side of the
	// horizontal plane. Larger fields use one equal-area sphere, accumulating
	// into the three facing axes. Normalize each axis against a white sky.
	const int steps = reach();
	constexpr int MAX_RAYS = 32;
	struct Ray {
		int offset[MAX_STEPS];
		Vector3 direction;
		Vector3 delta;
		int face[3];
		Vector3 weights;
	};
	Ray rays[MAX_RAYS];
	const bool directional = lobes() == 6;
	const int count = directional ? MAX_RAYS : 24;
	float total[6] = {};
	for (int i = 0; i < count; i++) {
		float angle = (directional ? i : i % 12) * 2.39996323f;
		float y = directional ? 1.0f - 2.0f * (i + 0.5f) / count : Math::sqrt((i % 12 + 0.5f) / 12.0f) * (i < 12 ? 1 : -1);
		float xz = Math::sqrt(1.0f - y * y);
		Ray &ray = rays[i];
		ray.direction = Vector3(Math::cos(angle) * xz, y, Math::sin(angle) * xz);
		ray.face[0] = int(y < 0);
		ray.face[1] = 2 + int(ray.direction.x < 0);
		ray.face[2] = 4 + int(ray.direction.z < 0);
		ray.weights = directional ? Vector3(Math::abs(y), Math::abs(ray.direction.x), Math::abs(ray.direction.z)) : Vector3(1, 0, 0);
		for (int d = 0; d < 3; d++) {
			total[ray.face[d]] += ray.weights[d];
		}
		ray.delta = ray.direction / largest(ray.direction.abs());
		for (int j = 0; j < steps; j++) {
			const Vector3i offset = Vector3i((ray.delta * (j + 1)).round());
			ray.offset[j] = index(offset.x, offset.y, offset.z);
		}
	}
	const int plane = width * width * height * 4;
	PackedByteArray output;
	output.resize(plane * lobes());
	uint8_t *base = output.ptrw();
	for (int y = 0; y < height; y++) {
		const int py = BASE + 1 + y * 2;
		for (int z = 0; z < width; z++) {
			for (int x = 0; x < width; x++) {
				const int start = index(steps + 1 + x * 2, py, steps + 1 + z * 2);
				Vector3 sum[6];
				float sky_weight[6] = {};
				for (int i = 0; i < count; i++) {
					const Ray &ray = rays[i];
					const int limit = ray.face[0] ? MIN(py, steps) : steps;
					int k = 0;
					int id = 0;
					int depth = 0;
					for (int j = 0; j < limit; j++) {
						k = start + ray.offset[j];
						id = volume[k];
						if (id > 0) {
							break;
						}
						depth -= id;
					}
					const float transmission = transmittance(depth, ray.delta);
					if (id <= 0) {
						if (ray.face[0] == 0) {
							for (int d = 0; d < (directional ? 3 : 1); d++) {
								sky_weight[ray.face[d]] += ray.weights[d] * transmission;
							}
						}
						continue;
					}
					const Cell &hit = surfaces[id];
					bool reverse = hit.normal.dot(ray.direction) > 0;
					const int face = id * 2 + int(reverse);
					Return &value = lit[face];
					if (!value.scattered) {
						const Vector3 normal = reverse ? -hit.normal : hit.normal;
						value.diffuse = direct_at(k, face, normal);
						if (directional) {
							value.diffuse += hit.albedo * scatter(k, normal);
						}
						value.scattered = true;
					}
					for (int d = 0; d < (directional ? 3 : 1); d++) {
						sum[ray.face[d]] += value.diffuse * (ray.weights[d] * transmission);
					}
				}
				for (int lobe = 0; lobe < lobes(); lobe++) {
					uint8_t *dst = base + plane * lobe;
					for (int channel = 0; channel < 3; channel++) {
						dst[channel] = uint8_t(255.0f * Math::sqrt(CLAMP(sum[lobe][channel] / (4.0f * total[lobe]), 0.0f, 1.0f)) + 0.5f);
					}
					dst[3] = uint8_t(255.0f * sky_weight[lobe] / total[lobe] + 0.5f);
				}
				base += 4;
			}
		}
	}
	return output;
}

bool RadianceGrid::publish(const Ref<Environment> &p_environment, const Vector3 &p_origin, const PackedByteArray &p_result, const Ref<RadianceGrid> &p_from, float p_share) {
	ERR_FAIL_COND_V(!width || p_environment.is_null() || !p_origin.is_finite() || p_result.size() != width * width * height * lobes() * 4, true);
	bool settled = true;
	PackedByteArray next = p_result;
	if (p_from.is_valid() && p_share < 1.0f && p_from->shown.size() == p_result.size() && p_from->width == width && Math::is_equal_approx(p_from->voxel, voxel)) {
		// Go part of the way from what's shown, probe by probe in the world. Probes the
		// old field didn't reach start at their own value, out where the field fades.
		const Vector3 moved = (centre - p_from->centre) / (2.0f * voxel);
		const int dx = Math::round(moved.x), dy = Math::round(moved.y), dz = Math::round(moved.z);
		const uint8_t *from = p_from->shown.ptr();
		const uint8_t *to = p_result.ptr();
		uint8_t *out = next.ptrw();
		for (int lobe = 0; lobe < lobes(); lobe++) {
			for (int y = 0; y < height; y++) {
				for (int z = 0; z < width; z++) {
					for (int x = 0; x < width; x++) {
						const int ox = x + dx, oy = y + dy, oz = z + dz;
						if (unsigned(ox) >= unsigned(width) || unsigned(oz) >= unsigned(width) || unsigned(oy) >= unsigned(height)) {
							continue;
						}
						const int at = 4 * (x + width * (z + width * (y + height * lobe)));
						const int was = 4 * (ox + width * (oz + width * (oy + height * lobe)));
						for (int k = 0; k < 4; k++) {
							const int gap = int(to[at + k]) - int(from[was + k]);
							if (gap == 0) {
								continue;
							}
							int step = Math::round(gap * p_share);
							step = step == 0 ? SIGN(gap) : step;
							out[at + k] = uint8_t(int(from[was + k]) + step);
							settled = settled && step == gap;
						}
					}
				}
			}
		}
	}
	shown = next;
	Vector<Ref<Image>> slices;
	const int bytes = width * width * 4;
	for (int i = 0; i < lobes() * height; i++) {
		slices.push_back(Image::create_from_data(width, width, false, Image::FORMAT_RGBA8, next.slice(i * bytes, (i + 1) * bytes)));
	}
	if (texture.is_null()) {
		texture.instantiate();
		Error err = texture->create(Image::FORMAT_RGBA8, width, width, height * lobes(), false, slices);
		if (err != OK) {
			texture.unref();
			ERR_FAIL_V_MSG(true, "Unable to create radiance grid texture.");
		}
	} else {
		texture->update(slices);
	}
	if (environment != p_environment) {
		detach();
		environment = p_environment;
	}
	bind(p_origin);
	return settled;
}

void RadianceGrid::bind(const Vector3 &p_origin) {
	const Vector3 local = centre - p_origin;
	const Vector4 transform(local.x, local.y, local.z, 0.5f / voxel);
	RS::get_singleton()->call_on_render_thread(callable_mp_static(&RendererRD::RadianceBinding::publish).bind(environment->get_rid(), texture->get_rid(), transform, uint64_t(get_instance_id())));
}

void RadianceGrid::rebase(const Vector3 &p_origin) {
	ERR_FAIL_COND(!p_origin.is_finite());
	if (environment.is_valid()) {
		bind(p_origin);
	}
}

void RadianceGrid::detach() {
	if (environment.is_valid() && RS::get_singleton()) {
		RS::get_singleton()->call_on_render_thread(callable_mp_static(&RendererRD::RadianceBinding::publish).bind(environment->get_rid(), RID(), Vector4(), uint64_t(get_instance_id())));
		environment.unref();
	}
}

RadianceGrid::~RadianceGrid() {
	detach();
}
