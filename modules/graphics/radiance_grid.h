#pragma once

#include "core/object/ref_counted.h"
#include "core/templates/local_vector.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"

// Geometry and the probe lattice live in stable map coordinates. Only the
// binding moves on a world shift. Trace uses no rendering APIs or scene nodes.
class RadianceGrid : public RefCounted {
	GDCLASS(RadianceGrid, RefCounted);

	struct Cell {
		Vector3 albedo;
		Vector3 normal;
	};
	LocalVector<int32_t> volume;
	LocalVector<Cell> surfaces;
	Vector3 centre;
	Vector3 corner;
	float voxel = 1.0f;
	int width = 0;
	int height = 0;
	int lobes() const { return width >= 32 ? 6 : 2; }
	int stride = 0;
	int levels = 0;
	static constexpr int MAX_STEPS = 28;
	int reach() const { return lobes() == 6 ? MAX_STEPS : 16; }
	static constexpr int BASE = 6;
	int index(int p_x, int p_y, int p_z) const { return p_x + stride * (p_z + stride * p_y); }
	bool inside(int p_x, int p_y, int p_z) const { return unsigned(p_x) < unsigned(stride) && unsigned(p_z) < unsigned(stride) && unsigned(p_y) < unsigned(levels); }
	void triangle(Vector3 p_a, Vector3 p_b, Vector3 p_c, const Vector3 &p_albedo);
	void stamp(const PackedVector4Array &p_samples, const Transform3D &p_pose, float p_density);
	float visibility(Vector3 p_from, Vector3 p_dir, int p_limit) const;

	PackedByteArray shown; // What the texture holds.
	Ref<ImageTexture3D> texture;
	Ref<Environment> environment;
	void bind(const Vector3 &p_origin);

protected:
	static void _bind_methods();

public:
	static PackedVector4Array bake_transmission(const PackedVector3Array &p_faces, float p_coverage);
	static Ref<RadianceGrid> voxelize(const Vector3 &p_centre, float p_spacing, int p_width, const Array &p_geometry, const Array &p_transmission = Array());
	PackedByteArray trace(const Vector3 &p_sun, const Color &p_energy, const Color &p_sky, const PackedFloat32Array &p_lights) const;
	bool publish(const Ref<Environment> &p_environment, const Vector3 &p_origin, const PackedByteArray &p_result, const Ref<RadianceGrid> &p_from = Ref<RadianceGrid>(), float p_share = 1.0f);
	void rebase(const Vector3 &p_origin);
	void detach();
	~RadianceGrid();
};
