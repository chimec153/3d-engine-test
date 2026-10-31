#pragma once

#include "../Types.h"

#include <cmath>

namespace Engine
{
	// Six clip-space planes pulled out of a view-projection matrix.
	//
	// Header-only and inline for the same reason Core/Noise.h is: each call
	// is a handful of arithmetic ops, nothing here touches D3D or global
	// state, and a caller in another module gets identical results.
	//
	// Convention notes, because getting either wrong silently culls the
	// whole scene (or nothing at all):
	//  · The engine multiplies row vectors: clip = p * VP. A clip-space
	//    component is therefore a *column* of VP dotted with (p, 1), which
	//    is why Col() reads down the rows.
	//  · D3D clip space keeps z in [0, w], so the near plane is z >= 0 and
	//    not z >= -w as it would be in OpenGL.
	//
	// A plane is stored as (nx, ny, nz, d) and "inside" means
	// nx*x + ny*y + nz*z + d >= 0.
	struct Frustum
	{
		Vector4 Plane[6];   // left, right, bottom, top, near, far
		bool    bValid = false;

		void FromViewProject(const Matrix& matVP)
		{
			const auto Col = [&matVP](int c)
			{
				return Vector4(matVP.ff[0][c], matVP.ff[1][c],
				               matVP.ff[2][c], matVP.ff[3][c]);
			};

			const Vector4 c0 = Col(0);
			const Vector4 c1 = Col(1);
			const Vector4 c2 = Col(2);
			const Vector4 c3 = Col(3);

			Plane[0] = Vector4(c3.x + c0.x, c3.y + c0.y, c3.z + c0.z, c3.w + c0.w);
			Plane[1] = Vector4(c3.x - c0.x, c3.y - c0.y, c3.z - c0.z, c3.w - c0.w);
			Plane[2] = Vector4(c3.x + c1.x, c3.y + c1.y, c3.z + c1.z, c3.w + c1.w);
			Plane[3] = Vector4(c3.x - c1.x, c3.y - c1.y, c3.z - c1.z, c3.w - c1.w);
			Plane[4] = c2;
			Plane[5] = Vector4(c3.x - c2.x, c3.y - c2.y, c3.z - c2.z, c3.w - c2.w);

			// Normalise so the plane equation gives a real distance — the
			// sphere test compares it against a radius in world units.
			for (int i = 0; i < 6; ++i)
			{
				const float fLen = std::sqrt(Plane[i].x * Plane[i].x
				                           + Plane[i].y * Plane[i].y
				                           + Plane[i].z * Plane[i].z);
				if (fLen > 1e-6f)
				{
					const float fInv = 1.f / fLen;
					Plane[i] = Vector4(Plane[i].x * fInv, Plane[i].y * fInv,
					                   Plane[i].z * fInv, Plane[i].w * fInv);
				}
			}

			bValid = true;
		}

		// Conservative: a sphere straddling a plane counts as visible, and an
		// unset frustum passes everything. Not knowing must never hide
		// geometry - a missing object is far worse than a wasted draw.
		bool SphereVisible(const Vector3& vCenter, float fRadius) const
		{
			if (!bValid)
			{
				return true;
			}

			for (int i = 0; i < 6; ++i)
			{
				const float fDist = Plane[i].x * vCenter.x
				                  + Plane[i].y * vCenter.y
				                  + Plane[i].z * vCenter.z
				                  + Plane[i].w;

				if (fDist < -fRadius)
				{
					return false;
				}
			}

			return true;
		}
	};
}
