// ============================================================================
// NBZ_Api.c - 4_World
// Gate used by every hook, plus the public third-party API.
// Server decisions are authoritative; client decisions are UX only.
// ============================================================================

class NBZ_Gate
{
	//! True when the operation must be denied. On the server a missing manager
	//! fails closed (PLAN failure policy).
	static bool Deny(Object subject, vector pos)
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			if (!manager)
				return true;
			return manager.IsDeniedSubject(subject, pos);
		}

		return NBZ_ClientCache.IsDeniedSubject(subject, pos);
	}

	static bool IsDeployItem(ItemBase item)
	{
		if (!item)
			return false;
		if (item.IsInherited(TentBase))
			return true;
		return item.IsBasebuildingKit();
	}

	//! Object that would be created: the item for tents (the item becomes the
	//! tent) and base-building kits (incl. mods that only implement
	//! IsBasebuildingKit), otherwise the projection entity.
	static Object SubjectForDeploy(ItemBase item, Hologram holo)
	{
		if (IsDeployItem(item))
			return item;
		if (holo)
		{
			EntityAI projection = holo.GetProjectionEntity();
			if (projection)
				return projection;
		}
		return item;
	}

	static bool IsAllowed(Object subject)
	{
		if (!subject)
			return false;
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			if (!manager)
				return false;
			return manager.IsAllowedObject(subject);
		}
		return NBZ_ClientCache.IsAllowedObject(subject);
	}

	//! Construction has different subject rules: Rebuilding is governed by
	//! blockRebuilding while the rest follows blockedTypes/allowedTypes.
	static bool DenyConstruction(ConstructionBase construction, Object parentObject, vector pos)
	{
		if (!construction)
			return false;

		if (construction.IsInherited(Rebuilding))
		{
			// An explicitly allowed parent building wins over the flag.
			if (IsAllowed(parentObject))
				return false;

			if (g_Game.IsDedicatedServer())
			{
				NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
				if (!manager)
					return true;
				return manager.IsDeniedRebuilding(pos);
			}
			return NBZ_ClientCache.IsDeniedRebuilding(pos);
		}

		return Deny(parentObject, pos);
	}

	static bool DenyConstructionTarget(Object targetObject, vector pos)
	{
		if (!targetObject)
			return false;
		EntityAI entity = EntityAI.Cast(targetObject);
		if (!entity)
			return false;
		ConstructionBase construction = ConstructionBase.Cast(entity.GetConstructionBasic());
		return DenyConstruction(construction, targetObject, pos);
	}

	static void Notify(PlayerBase player)
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			if (manager)
				manager.NotifyDenied(player);
			return;
		}
		NBZ_ClientCache.NotifyDenied();
	}

	static void LogDeny(string context, Object subject, vector pos, PlayerBase player)
	{
		if (!g_Game.IsDedicatedServer())
			return;
		NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
		if (manager)
			manager.LogDeny(context, subject, pos, player);
	}

	static bool IsRebuilding(ConstructionBase construction)
	{
		return construction && construction.IsInherited(Rebuilding);
	}
}

//! Public API for third-party adapters. Server authoritative; on the client it
//! uses the mirrored revision and never blocks before the first sync.
bool NBZ_IsBlocked(vector pos)
{
	if (g_Game.IsDedicatedServer())
	{
		NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
		if (!manager)
			return true;
		return manager.IsPositionInZone(pos);
	}

	return NBZ_ClientCache.IsPositionInZone(pos);
}

//! Subject-aware variant: only blocks classes covered by blockedTypes and not
//! overridden by allowedTypes (plus Rebuilding when blockRebuilding is on).
bool NBZ_IsSubjectBlocked(Object subject, vector pos)
{
	return NBZ_Gate.Deny(subject, pos);
}
