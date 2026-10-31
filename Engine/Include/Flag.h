#pragma once

namespace Engine
{
	enum class LIGHT_TYPE
	{
		POINT,
		SPOT,
		DIRECTIONAL,
		END
	};

	enum class AXIS_TYPE
	{
		X,
		Y,
		Z,
		END
	};

	enum class TEXTURE_MAP_TYPE
	{
		NONE,
		DIFFUSE,
		NORMAL,
		SPECULAR = 0b100,
		EMISSIVE = 0b1000,
		END
	};

	enum class SCENE_TYPE
	{
		CURRENT,
		NEXT,
		END
	};

	enum class BINDABLE_TYPE
	{
		NONE,
		VERTEX_BUFFER,
		INDEX_BUFFER,
		VERTEX_SHADER,
		HULL_SHADER,
		DOMAIN_SHADER,
		GEOMETRY_SHADER,
		PIXEL_SHADER,
		TEXTURE,
		MATERIAL,
		TRANSFORM,
		INPUTLAYOUT,
		TOPOLOGY,
		MESH,
		TERRAIN,
		COLLIDER_LINE,
		COLLIDER_SPHERE,
		COLLIDER_MESH,
		COLLIDER_OBB,
		ANIMATION,
		AGENT,
		NAV_MESH,
		LIGHT,
		PARTICLE,
		DECAL,
		PAPERBURN,
		FLUID,
		SKYBOX,
		CLOTH,
		CAMERA,
		DRAWABLE,
		BLEND_STATE,
		DEPTH_STENCIL_STATE,
		RASTERIZER_STATE,
		MOUSE,
		UIRENDERER,
		SOUND,
		UI_FRAME,
		UI_IMAGE,
		UI_GAUGE,
		END
	};

	enum class COLLIDER_TYPE
	{
		NONE,
		LINE,
		SPHERE,
		MESH,
		TERRAIN,
		OBB,
		END
	};

	enum class COLLISION_CHANNEL
	{
		NORMAL = 0x1,
		UI = 0x2,
		END
	};

	// Object-type tag for per-collider pair filtering. Orthogonal to
	// COLLISION_CHANNEL (which separates camera-pass: NORMAL vs UI).
	// Each Collider stores:
	//   m_eGroup — which group THIS collider belongs to (single bit)
	//   m_eMask  — which groups it WANTS to collide with (OR'd bits)
	// Pair passes filter iff (A.group & B.mask) && (B.group & A.mask).
	// Defaults (DEFAULT / ALL) preserve the pre-filter behaviour for any
	// collider that hasn't been categorised yet.
	enum class COLLISION_GROUP : unsigned int
	{
		NONE        = 0,
		DEFAULT     = 1u << 0,
		PLAYER      = 1u << 1,
		ENEMY       = 1u << 2,
		BULLET      = 1u << 3,
		PICKUP      = 1u << 4,
		CAMERA_LINE = 1u << 5,
		TERRAIN     = 1u << 6,
		TOWER       = 1u << 7,
		ALL         = 0xFFFFFFFFu
	};

	inline COLLISION_GROUP operator|(COLLISION_GROUP a, COLLISION_GROUP b)
	{
		return static_cast<COLLISION_GROUP>(
			static_cast<unsigned int>(a) | static_cast<unsigned int>(b));
	}
	inline unsigned int operator&(COLLISION_GROUP a, COLLISION_GROUP b)
	{
		return static_cast<unsigned int>(a) & static_cast<unsigned int>(b);
	}

	enum class COLLISION_TYPE
	{
		BEGIN,
		STAY,
		LAST,
		END
	};

	enum class BOUNDING_VOLUME_TYPE
	{
		NONE,
		SPHERE,
		BOX,
		ELIPSOID,
		CYLINDER,
		END
	};

	enum class OBJECT_TYPE
	{
		NONE,
		BIND,
		DRAW,
		COLLIDER,
		END
	};

	enum class RENDER_LAYER
	{
		OPACUE,
		DECAL,
		ALPHA,
		BLUR,
		UI,
		END
	};

	// Which frame phases an object actually uses. Layer skips an object in
	// the phases it does not claim, the way Unreal lets an actor opt out of
	// ticking.
	//
	// The default is every phase, so nothing changes until a creator says
	// otherwise. That matters because the cost is not the call itself: the
	// base implementations walk the object's whole component list, and in a
	// debug build that walk (checked iterators) is most of the phase. On a
	// 128x128 map the props - water strips, grass tiles, terrain chunks -
	// are ~2,000 of ~2,400 objects and carry nothing but a Transform and a
	// MeshRenderer, so Input / Update / FixedUpdate / Collision were walked
	// for them to reach empty overrides.
	enum TICK_PHASE : unsigned
	{
		TICK_INPUT       = 1u << 0,
		TICK_UPDATE      = 1u << 1,
		TICK_FIXEDUPDATE = 1u << 2,
		TICK_COLLISION   = 1u << 3,
		TICK_POSTUPDATE  = 1u << 4,
		TICK_PREDRAW     = 1u << 5,

		TICK_ALL         = 0x3Fu,
		// A prop somebody else moves: its Transform still needs to rebuild
		// matrices (POSTUPDATE) and its renderer still needs to register
		// (PREDRAW), but it has no logic of its own.
		TICK_VISUAL_ONLY = TICK_POSTUPDATE | TICK_PREDRAW,
	};

	enum class CAMERA_TYPE
	{
		NORMAL,
		UI,
		END
	};
}