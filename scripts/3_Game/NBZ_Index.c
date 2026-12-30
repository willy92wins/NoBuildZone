// ============================================================================
// NBZ_Index.c - 3_Game
// Uniform-grid spatial index over world X/Z. Built once, never mutated while
// it is being queried: callers build a candidate and swap the reference.
// ============================================================================

class NBZ_ZoneIndex
{
	protected float m_CellSize;
	protected float m_WorldSize;
	protected int m_CellCountX;
	protected int m_CellCountZ;
	protected float m_MinCoord;
	protected float m_MaxCoord;

	protected ref array<ref set<int>> m_Cells;
	protected ref array<int> m_LargeShapes;
	protected ref array<ref NBZ_Zone> m_Zones;

	void NBZ_ZoneIndex()
	{
		m_Cells = new array<ref set<int>>;
		m_LargeShapes = new array<int>;
		m_Zones = new array<ref NBZ_Zone>;
		m_CellSize = NBZ_Limits.DEFAULT_CELL_METERS;
		m_WorldSize = 15360.0;
		m_CellCountX = 1;
		m_CellCountZ = 1;
		m_MinCoord = -NBZ_Limits.MAX_COORD_PAD - NBZ_Limits.MAX_RADIUS;
		m_MaxCoord = m_WorldSize + NBZ_Limits.MAX_COORD_PAD + NBZ_Limits.MAX_RADIUS;
	}

	void Build(array<ref NBZ_Zone> zones, int requestedCellMeters, float worldSize)
	{
		m_Zones = zones;
		if (!m_Zones)
			m_Zones = new array<ref NBZ_Zone>;

		m_CellSize = requestedCellMeters;
		if (m_CellSize < NBZ_Limits.MIN_CELL_METERS)
			m_CellSize = NBZ_Limits.MIN_CELL_METERS;
		if (m_CellSize > NBZ_Limits.MAX_CELL_METERS)
			m_CellSize = NBZ_Limits.MAX_CELL_METERS;

		m_WorldSize = worldSize;
		if (!(m_WorldSize > 0.0))
			m_WorldSize = 15360.0;

		m_MinCoord = -NBZ_Limits.MAX_COORD_PAD - NBZ_Limits.MAX_RADIUS;
		m_MaxCoord = m_WorldSize + NBZ_Limits.MAX_COORD_PAD + NBZ_Limits.MAX_RADIUS;

		m_CellCountX = (int)Math.Ceil(m_WorldSize / m_CellSize);
		if (m_CellCountX < 1)
			m_CellCountX = 1;
		m_CellCountZ = m_CellCountX;

		int totalCells = m_CellCountX * m_CellCountZ;
		m_Cells = new array<ref set<int>>;
		m_Cells.Resize(totalCells);
		m_LargeShapes = new array<int>;

		int i;
		for (i = 0; i < m_Zones.Count(); i = i + 1)
		{
			NBZ_Zone zone = m_Zones[i];
			if (!zone || !zone.enabled)
				continue;

			if (zone.shape == NBZ_EShape.POLYLINE)
			{
				IndexPolyline(i, zone);
			}
			else if (zone.shape == NBZ_EShape.POLYGON)
			{
				IndexPolygon(i, zone);
			}
			else
			{
				IndexRect(i, zone.minX, zone.minZ, zone.maxX, zone.maxZ);
			}
		}
	}

	protected bool RectCellCountExceeds(float minX, float minZ, float maxX, float maxZ)
	{
		int x0 = CellX(minX);
		int x1 = CellX(maxX);
		int z0 = CellZ(minZ);
		int z1 = CellZ(maxZ);
		int cells = (x1 - x0 + 1) * (z1 - z0 + 1);
		return cells > NBZ_Limits.MAX_CELLS_PER_SHAPE;
	}

	protected void IndexPolygon(int zoneIndex, NBZ_Zone zone)
	{
		// A polygon boundary point is reconstructed with the same float32
		// temporaries as NBZ_Geo.DistSqToSegment. The t=1 endpoint can differ
		// from the stored vertex, so include exact vertices and reconstructed
		// endpoints for every edge, including the closing edge.
		float minX = zone.minX;
		float minZ = zone.minZ;
		float maxX = zone.maxX;
		float maxZ = zone.maxZ;
		float pad;

		int count = 0;
		if (zone.points)
			count = zone.points.Count();

		int i;
		vector a;
		vector b;
		float abx;
		float abz;
		float rx;
		float rz;

		if (count >= 2)
		{
			for (i = 0; i < count; i = i + 1)
			{
				a = zone.points[i];
				if (i + 1 < count)
					b = zone.points[i + 1];
				else
					b = zone.points[0];

				abx = b[0] - a[0];
				abz = b[2] - a[2];
				rx = a[0] + (abx * 1.0);
				rz = a[2] + (abz * 1.0);

				minX = Math.Min(minX, Math.Min(a[0], b[0]));
				maxX = Math.Max(maxX, Math.Max(a[0], b[0]));
				minX = Math.Min(minX, rx);
				maxX = Math.Max(maxX, rx);

				minZ = Math.Min(minZ, Math.Min(a[2], b[2]));
				maxZ = Math.Max(maxZ, Math.Max(a[2], b[2]));
				minZ = Math.Min(minZ, rz);
				maxZ = Math.Max(maxZ, rz);
			}
		}

		// One EPS covers the accepted geometric boundary band; the second
		// covers residual float32 rounding in the distance/epsilon test and in
		// these padded bounds. IndexRect still applies MAX_CELLS_PER_SHAPE.
		pad = NBZ_Limits.BOUNDARY_EPS * 2.0;
		IndexRect(zoneIndex, minX - pad, minZ - pad, maxX + pad, maxZ + pad);
	}

	protected void IndexPolyline(int zoneIndex, NBZ_Zone zone)
	{
		// A single huge segment would otherwise explode the grid: index the
		// whole shape in the linear "large" list instead.
		float halfWidth = zone.width * 0.5;
		vector a;
		vector b;
		float minX;
		float maxX;
		float minZ;
		float maxZ;
		int s;
		for (s = 0; s + 1 < zone.points.Count(); s = s + 1)
		{
			a = zone.points[s];
			b = zone.points[s + 1];
			minX = Math.Min(a[0], b[0]) - halfWidth;
			maxX = Math.Max(a[0], b[0]) + halfWidth;
			minZ = Math.Min(a[2], b[2]) - halfWidth;
			maxZ = Math.Max(a[2], b[2]) + halfWidth;
			if (RectCellCountExceeds(minX, minZ, maxX, maxZ))
			{
				m_LargeShapes.Insert(zoneIndex);
				return;
			}
		}

		for (s = 0; s + 1 < zone.points.Count(); s = s + 1)
		{
			a = zone.points[s];
			b = zone.points[s + 1];
			minX = Math.Min(a[0], b[0]) - halfWidth;
			maxX = Math.Max(a[0], b[0]) + halfWidth;
			minZ = Math.Min(a[2], b[2]) - halfWidth;
			maxZ = Math.Max(a[2], b[2]) + halfWidth;
			IndexRect(zoneIndex, minX, minZ, maxX, maxZ);
		}
	}

	protected void IndexRect(int zoneIndex, float minX, float minZ, float maxX, float maxZ)
	{
		if (RectCellCountExceeds(minX, minZ, maxX, maxZ))
		{
			m_LargeShapes.Insert(zoneIndex);
			return;
		}

		int x0 = CellX(minX);
		int x1 = CellX(maxX);
		int z0 = CellZ(minZ);
		int z1 = CellZ(maxZ);

		int ix;
		int iz;
		for (ix = x0; ix <= x1; ix = ix + 1)
		{
			for (iz = z0; iz <= z1; iz = iz + 1)
			{
				int cellIndex = (iz * m_CellCountX) + ix;
				set<int> cell = m_Cells[cellIndex];
				if (!cell)
				{
					cell = new set<int>;
					m_Cells[cellIndex] = cell;
				}
				cell.Insert(zoneIndex);
			}
		}
	}

	protected int CellX(float x)
	{
		int cell = (int)Math.Floor(x / m_CellSize);
		if (cell < 0)
			cell = 0;
		if (cell >= m_CellCountX)
			cell = m_CellCountX - 1;
		return cell;
	}

	protected int CellZ(float z)
	{
		int cell = (int)Math.Floor(z / m_CellSize);
		if (cell < 0)
			cell = 0;
		if (cell >= m_CellCountZ)
			cell = m_CellCountZ - 1;
		return cell;
	}

	bool IsBlocked(vector pos)
	{
		if (!m_Zones || m_Zones.Count() == 0)
			return false;

		float x = pos[0];
		float z = pos[2];
		if (x < m_MinCoord || x > m_MaxCoord || z < m_MinCoord || z > m_MaxCoord)
			return false;

		int cellIndex = (CellZ(z) * m_CellCountX) + CellX(x);
		set<int> cell = m_Cells[cellIndex];
		int i;
		if (cell)
		{
			int count = cell.Count();
			for (i = 0; i < count; i = i + 1)
			{
				int zoneIndex = cell.Get(i);
				if (zoneIndex >= 0 && zoneIndex < m_Zones.Count())
				{
					NBZ_Zone zone = m_Zones[zoneIndex];
					if (zone && zone.Contains(x, z))
						return true;
				}
			}
		}

		for (i = 0; i < m_LargeShapes.Count(); i = i + 1)
		{
			int largeIndex = m_LargeShapes[i];
			if (largeIndex >= 0 && largeIndex < m_Zones.Count())
			{
				NBZ_Zone largeZone = m_Zones[largeIndex];
				if (largeZone && largeZone.Contains(x, z))
					return true;
			}
		}

		return false;
	}

	int GetZoneCount()
	{
		if (!m_Zones)
			return 0;
		return m_Zones.Count();
	}

	array<ref NBZ_Zone> GetZones()
	{
		return m_Zones;
	}
}
