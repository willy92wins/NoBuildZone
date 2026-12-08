// ============================================================================
// NBZ_Zone.c - 3_Game
// JSON schema, runtime zone geometry and validation.
// Geometry is world X/Z in metres. Y is ignored everywhere.
// ============================================================================

class NBZ_ZoneJson
{
	string id;
	string name;
	bool enabled;
	string shape;
	ref array<float> center;
	float radius;
	float width;
	ref array<ref array<float>> points;

	// Missing "enabled" must not silently disable a zone (fail-open). An
	// explicit false still disables it; the JSON serializer only overwrites
	// this default when the key is present.
	void NBZ_ZoneJson()
	{
		enabled = true;
	}
}

class NBZ_ZonesFile
{
	int version;
	string world;
	ref array<ref NBZ_ZoneJson> zones;
}

class NBZ_Geo
{
	static float DistSqToSegment(float px, float pz, float ax, float az, float bx, float bz)
	{
		float abx = bx - ax;
		float abz = bz - az;
		float apx = px - ax;
		float apz = pz - az;
		float abLenSq = (abx * abx) + (abz * abz);

		if (abLenSq <= 0.0)
			return (apx * apx) + (apz * apz);

		float t = ((apx * abx) + (apz * abz)) / abLenSq;
		if (t < 0.0)
			t = 0.0;
		if (t > 1.0)
			t = 1.0;

		float dx = px - (ax + (abx * t));
		float dz = pz - (az + (abz * t));
		return (dx * dx) + (dz * dz);
	}

	static float PolygonAreaAbs(array<vector> points)
	{
		int count = points.Count();
		if (count < 3)
			return 0.0;

		// Use coordinates relative to the first vertex. Absolute Chernarus-like
		// coordinates lose small polygons to float32 cancellation in the shoelace
		// products.
		float originX = points[0][0];
		float originZ = points[0][2];
		float twiceArea = 0.0;
		int i;
		for (i = 0; i < count; i = i + 1)
		{
			vector a = points[i];
			vector b = points[(i + 1) % count];
			float ax = a[0] - originX;
			float az = a[2] - originZ;
			float bx = b[0] - originX;
			float bz = b[2] - originZ;
			twiceArea = twiceArea + ((ax * bz) - (bx * az));
		}
		return Math.AbsFloat(twiceArea) * 0.5;
	}

	static bool InWorldRange(float value, float worldSize)
	{
		float minValue = -NBZ_Limits.MAX_COORD_PAD;
		float maxValue = worldSize + NBZ_Limits.MAX_COORD_PAD;
		return value >= minValue && value <= maxValue;
	}
}

class NBZ_Zone
{
	string id;
	string name;
	bool enabled;
	int shape;
	vector center;
	float radius;
	float width;
	ref array<vector> points;

	// Precomputed bounds (world X/Z).
	float minX;
	float maxX;
	float minZ;
	float maxZ;

	// Flattened [x,z,x,z,...] for Math2D.IsPointInPolygon.
	ref array<float> flat;

	void NBZ_Zone()
	{
		points = new array<vector>;
		flat = new array<float>;
	}

	void PrepareFromPoints(array<vector> sourcePoints)
	{
		points = new array<vector>;
		flat = new array<float>;

		int i;
		for (i = 0; i < sourcePoints.Count(); i = i + 1)
		{
			vector p = sourcePoints[i];
			points.Insert(p);
			if (shape == NBZ_EShape.POLYGON)
			{
				flat.Insert(p[0]);
				flat.Insert(p[2]);
			}
		}
		RecalcBounds();
	}

	void RecalcBounds()
	{
		if (shape == NBZ_EShape.CIRCLE)
		{
			minX = center[0] - radius;
			maxX = center[0] + radius;
			minZ = center[2] - radius;
			maxZ = center[2] + radius;
			return;
		}

		if (points.Count() == 0)
		{
			minX = center[0];
			maxX = center[0];
			minZ = center[2];
			maxZ = center[2];
			return;
		}

		minX = points[0][0];
		maxX = points[0][0];
		minZ = points[0][2];
		maxZ = points[0][2];
		int i;
		for (i = 1; i < points.Count(); i = i + 1)
		{
			vector p = points[i];
			if (p[0] < minX)
				minX = p[0];
			if (p[0] > maxX)
				maxX = p[0];
			if (p[2] < minZ)
				minZ = p[2];
			if (p[2] > maxZ)
				maxZ = p[2];
		}

		if (shape == NBZ_EShape.POLYLINE)
		{
			float halfWidth = width * 0.5;
			minX = minX - halfWidth;
			maxX = maxX + halfWidth;
			minZ = minZ - halfWidth;
			maxZ = maxZ + halfWidth;
		}
	}

	bool Contains(float x, float z)
	{
		if (!enabled)
			return false;

		int i;
		vector a;
		vector b;
		float distSq;

		if (shape == NBZ_EShape.CIRCLE)
		{
			float dx = x - center[0];
			float dz = z - center[2];
			return ((dx * dx) + (dz * dz)) <= (radius * radius);
		}

		if (shape == NBZ_EShape.POLYLINE)
		{
			float halfWidthSq = (width * 0.5) * (width * 0.5);
			for (i = 0; i + 1 < points.Count(); i = i + 1)
			{
				a = points[i];
				b = points[i + 1];
				distSq = NBZ_Geo.DistSqToSegment(x, z, a[0], a[2], b[0], b[2]);
				if (distSq <= halfWidthSq)
					return true;
			}
			return false;
		}

		if (shape == NBZ_EShape.POLYGON)
		{
			if (Math2D.IsPointInPolygon(flat, x, z))
				return true;

			// Boundary counts as inside even if Math2D excludes it.
			float epsSq = NBZ_Limits.BOUNDARY_EPS * NBZ_Limits.BOUNDARY_EPS;
			for (i = 0; i < points.Count(); i = i + 1)
			{
				a = points[i];
				b = points[(i + 1) % points.Count()];
				distSq = NBZ_Geo.DistSqToSegment(x, z, a[0], a[2], b[0], b[2]);
				if (distSq <= epsSq)
					return true;
			}
			return false;
		}

		return false;
	}

	int EstimateWireBytes()
	{
		int bytes = id.Length() + name.Length() + 48;
		bytes = bytes + (points.Count() * 8);
		return bytes;
	}

	vector GetBoundarySample(int sampleIndex)
	{
		if (shape == NBZ_EShape.CIRCLE)
		{
			int slot = sampleIndex % 16;
			float angle = slot * 0.39269908; // 2*PI/16
			return Vector(center[0] + (Math.Cos(angle) * radius), 0.0, center[2] + (Math.Sin(angle) * radius));
		}

		if (points.Count() == 0)
			return center;

		if (shape == NBZ_EShape.POLYLINE && points.Count() >= 2)
		{
			int seg = sampleIndex % (points.Count() - 1);
			vector a = points[seg];
			vector b = points[seg + 1];
			return (a + b) * 0.5;
		}

		return points[sampleIndex % points.Count()];
	}
}

class NBZ_ZoneValidator
{
	static bool HasEnabledForEveryZone(string rawJson, int zoneCount)
	{
		if (zoneCount <= 0)
			return true;
		if (!rawJson || rawJson == "")
			return false;

		// JsonSerializer cannot report whether an optional bool key was
		// present. The file is rejected unless each declared zone carries the
		// key, because a missing `enabled` would otherwise be resolved from a
		// default instead of the file the admin wrote.
		int found = 0;
		int position = 0;
		while (true)
		{
			int index = rawJson.IndexOfFrom(position, "\"enabled\"");
			if (index < 0)
				break;
			found = found + 1;
			position = index + 9;
		}
		return found >= zoneCount;
	}

	static int ShapeFromString(string shapeName)
	{
		if (shapeName == "circle")
			return NBZ_EShape.CIRCLE;
		if (shapeName == "polyline")
			return NBZ_EShape.POLYLINE;
		if (shapeName == "polygon")
			return NBZ_EShape.POLYGON;
		return -1;
	}

	static bool ValidatePoint(array<float> point, float worldSize)
	{
		if (!point)
			return false;
		if (point.Count() != 2)
			return false;
		if (!NBZ_Geo.InWorldRange(point[0], worldSize))
			return false;
		if (!NBZ_Geo.InWorldRange(point[1], worldSize))
			return false;
		return true;
	}

	//! Validates the whole file. On any error the file is rejected and no
	//! runtime zone is produced.
	static bool BuildRuntime(NBZ_ZonesFile file, string worldName, float worldSize, out array<ref NBZ_Zone> runtimeZones, out string error)
	{
		runtimeZones = new array<ref NBZ_Zone>;
		error = "";

		if (!file)
		{
			error = "file object is null";
			return false;
		}
		if (file.version != 1)
		{
			error = "unsupported version " + file.version.ToString();
			return false;
		}
		string fileWorld = file.world;
		if (!fileWorld || fileWorld != worldName)
		{
			error = "world mismatch: file=" + fileWorld + " running=" + worldName;
			return false;
		}
		if (!file.zones)
		{
			error = "zones array is missing";
			return false;
		}
		if (file.zones.Count() > NBZ_Limits.MAX_ZONES)
		{
			error = "too many zones: " + file.zones.Count().ToString();
			return false;
		}

		map<string, bool> seenIds = new map<string, bool>;
		int i;
		for (i = 0; i < file.zones.Count(); i = i + 1)
		{
			NBZ_ZoneJson jsonZone = file.zones[i];
			string zoneError;
			NBZ_Zone runtimeZone = BuildOne(jsonZone, worldName, worldSize, seenIds, zoneError);
			if (!runtimeZone)
			{
				error = "zone #" + i.ToString() + ": " + zoneError;
				runtimeZones.Clear();
				return false;
			}
			runtimeZones.Insert(runtimeZone);
		}

		return true;
	}

	static NBZ_Zone BuildOne(NBZ_ZoneJson jsonZone, string worldName, float worldSize, map<string, bool> seenIds, out string error)
	{
		error = "";

		if (!jsonZone)
		{
			error = "null zone entry";
			return null;
		}
		if (!jsonZone.id)
		{
			error = "missing id";
			return null;
		}
		if (jsonZone.id.Length() < 1 || jsonZone.id.Length() > NBZ_Limits.MAX_ID_LEN)
		{
			error = "id must be 1-" + NBZ_Limits.MAX_ID_LEN.ToString() + " chars";
			return null;
		}
		if (seenIds.Contains(jsonZone.id))
		{
			error = "duplicate id " + jsonZone.id;
			return null;
		}
		seenIds.Set(jsonZone.id, true);

		string zoneName = jsonZone.name;
		if (!zoneName)
			zoneName = "";
		if (zoneName.Length() > NBZ_Limits.MAX_NAME_LEN)
		{
			error = "name longer than " + NBZ_Limits.MAX_NAME_LEN.ToString() + " chars";
			return null;
		}

		if (!jsonZone.shape)
		{
			error = "missing shape";
			return null;
		}
		int shape = ShapeFromString(jsonZone.shape);
		if (shape < 0)
		{
			error = "unknown shape '" + jsonZone.shape + "'";
			return null;
		}

		NBZ_Zone zone = new NBZ_Zone;
		zone.id = jsonZone.id;
		zone.name = zoneName;
		zone.enabled = jsonZone.enabled;
		zone.shape = shape;
		zone.radius = jsonZone.radius;
		zone.width = jsonZone.width;

		if (shape == NBZ_EShape.CIRCLE)
		{
			if (!jsonZone.center || jsonZone.center.Count() != 2)
			{
				error = "circle needs center [x,z]";
				return null;
			}
			if (!NBZ_Geo.InWorldRange(jsonZone.center[0], worldSize) || !NBZ_Geo.InWorldRange(jsonZone.center[1], worldSize))
			{
				error = "circle center out of range";
				return null;
			}
			if (!(jsonZone.radius > 0.0) || jsonZone.radius > NBZ_Limits.MAX_RADIUS)
			{
				error = "circle radius out of range";
				return null;
			}

			zone.center = Vector(jsonZone.center[0], 0.0, jsonZone.center[1]);
			zone.points = new array<vector>;
			zone.flat = new array<float>;
			zone.RecalcBounds();
			return zone;
		}

		if (!jsonZone.points || jsonZone.points.Count() < 2)
		{
			error = "shape needs at least 2 points";
			return null;
		}
		if (jsonZone.points.Count() > NBZ_Limits.MAX_VERTICES)
		{
			error = "more than " + NBZ_Limits.MAX_VERTICES.ToString() + " vertices";
			return null;
		}

		array<vector> pts = new array<vector>;
		int p;
		for (p = 0; p < jsonZone.points.Count(); p = p + 1)
		{
			array<float> point = jsonZone.points[p];
			if (!ValidatePoint(point, worldSize))
			{
				error = "invalid point #" + p.ToString();
				return null;
			}
			pts.Insert(Vector(point[0], 0.0, point[1]));
		}

		if (shape == NBZ_EShape.POLYGON)
		{
			if (pts.Count() < 3)
			{
				error = "polygon needs at least 3 points";
				return null;
			}
			if (NBZ_Geo.PolygonAreaAbs(pts) <= 0.000001)
			{
				error = "polygon has zero area";
				return null;
			}
		}
		else
		{
			// POLYLINE
			if (!(jsonZone.width > 0.0) || jsonZone.width > NBZ_Limits.MAX_RADIUS)
			{
				error = "polyline width out of range";
				return null;
			}

			int s;
			for (s = 0; s + 1 < pts.Count(); s = s + 1)
			{
				vector a = pts[s];
				vector b = pts[s + 1];
				float dx = b[0] - a[0];
				float dz = b[2] - a[2];
				if (((dx * dx) + (dz * dz)) <= 0.000001)
				{
					error = "polyline has a zero-length segment";
					return null;
				}
			}
		}

		zone.center = pts[0];
		zone.PrepareFromPoints(pts);
		return zone;
	}
}
