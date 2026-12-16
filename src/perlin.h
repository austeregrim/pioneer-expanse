// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _PERLIN_H
#define _PERLIN_H

#include "vector3.h"

double noise(const vector3d &p);
double noise_with_deriv(const vector3d &p, vector3d &outGrad);

#endif /* _PERLIN_H */
