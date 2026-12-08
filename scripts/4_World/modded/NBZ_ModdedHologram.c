// ============================================================================
// NBZ_ModdedHologram.c - 4_World/modded
// H1/H2: tint the hologram red inside a zone without touching SetIsColliding.
// m_IsColliding is only read by IsColliding(), so OR-ing there survives other
// mods that call SetIsColliding(false).
// ============================================================================

modded class Hologram
{
	protected bool m_NBZ_Blocked;
	protected bool m_NBZ_CacheValid;
	protected vector m_NBZ_CachedPosition;
	protected vector m_NBZ_CachedRotation;
	protected int m_NBZ_CachedRevision;

	bool NBZ_IsBlockedByZone()
	{
		return m_NBZ_Blocked;
	}

	override void EvaluateCollision(ItemBase action_item = null)
	{
		super.EvaluateCollision(action_item);
		NBZ_UpdateBlockedState();
	}

	override bool IsColliding()
	{
		return super.IsColliding() || m_NBZ_Blocked;
	}

	protected int NBZ_GetRevision()
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			if (manager)
				return manager.GetRevision();
			return -1;
		}
		return NBZ_ClientCache.GetRevision();
	}

	protected bool NBZ_FootprintCornersEnabled()
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			return manager && manager.GetFootprintCorners();
		}
		return NBZ_ClientCache.GetFootprintCorners();
	}

	protected void NBZ_UpdateBlockedState()
	{
		if (!m_Projection)
		{
			m_NBZ_Blocked = false;
			return;
		}

		if (!g_Game.IsDedicatedServer() && !NBZ_ClientCache.HasData())
			NBZ_ClientCache.RequestSyncIfNeeded();

		vector pos = GetProjectionPosition();
		vector rotation = GetProjectionOrientation();
		int revision = NBZ_GetRevision();

		// Keep the cached blocked state: do not clear it before this return or
		// the next frame would show the hologram as placeable.
		if (m_NBZ_CacheValid && m_NBZ_CachedRevision == revision && vector.DistanceSq(pos, m_NBZ_CachedPosition) < 0.01 && vector.DistanceSq(rotation, m_NBZ_CachedRotation) < 0.0001)
			return;

		m_NBZ_Blocked = false;

		if (NBZ_HologramSubjectBlocked(pos))
		{
			m_NBZ_Blocked = true;
		}
		else if (NBZ_FootprintCornersEnabled())
		{
			if (NBZ_HologramSubjectBlocked(m_Projection.CoordToParent(GetLeftCloseProjectionVector())))
				m_NBZ_Blocked = true;
			else if (NBZ_HologramSubjectBlocked(m_Projection.CoordToParent(GetRightCloseProjectionVector())))
				m_NBZ_Blocked = true;
			else if (NBZ_HologramSubjectBlocked(m_Projection.CoordToParent(GetLeftFarProjectionVector())))
				m_NBZ_Blocked = true;
			else if (NBZ_HologramSubjectBlocked(m_Projection.CoordToParent(GetRightFarProjectionVector())))
				m_NBZ_Blocked = true;
		}

		if (m_NBZ_Blocked && !g_Game.IsDedicatedServer() && NBZ_ClientCache.HasData())
		{
			NBZ_ClientCache.NotifyDenied();
		}

		m_NBZ_CachedPosition = pos;
		m_NBZ_CachedRotation = rotation;
		m_NBZ_CachedRevision = revision;
		m_NBZ_CacheValid = true;
	}

	protected bool NBZ_HologramSubjectBlocked(vector pos)
	{
		// Tents and base-building kits are their item (the tent item becomes
		// the tent; a kit's projection may be a shared placeholder). Other
		// deployables use the projection entity. See NBZ_Gate.SubjectForDeploy.
		Object subject = NBZ_Gate.SubjectForDeploy(m_Parent, this);
		return NBZ_Gate.Deny(subject, pos);
	}
}
