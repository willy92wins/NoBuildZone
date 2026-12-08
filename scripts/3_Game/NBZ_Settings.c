// ============================================================================
// NBZ_Settings.c - 3_Game
// settings.json schema, defaults and the resolved class rule set.
// ============================================================================

class NBZ_Settings
{
	int version;
	ref array<string> admins;
	ref array<string> blockedTypes;
	ref array<string> allowedTypes;
	bool blockRebuilding;
	bool blockBarbedWire;
	bool footprintCorners;
	int gridCellMeters;
	bool notifyPlayers;
	string onLoadError;

	void NBZ_Settings()
	{
		ApplyDefaults();
	}

	void ApplyDefaults()
	{
		version = 1;
		admins = new array<string>;
		blockedTypes = new array<string>;
		allowedTypes = new array<string>;

		blockedTypes.Insert("KitBase");
		blockedTypes.Insert("TentBase");
		blockedTypes.Insert("BaseBuildingBase");

		allowedTypes.Insert("ShelterKit");
		allowedTypes.Insert("ShelterSite");
		allowedTypes.Insert("ShelterBase");
		allowedTypes.Insert("DeployableContainer_Base");
		allowedTypes.Insert("PowerGeneratorBase");
		allowedTypes.Insert("Refridgerator");
		allowedTypes.Insert("BatteryCharger");
		allowedTypes.Insert("CableReel");
		allowedTypes.Insert("FireplaceBase");
		allowedTypes.Insert("TrapBase");
		allowedTypes.Insert("TrapSpawnBase");
		allowedTypes.Insert("ExplosivesBase");
		allowedTypes.Insert("GardenBase");

		blockRebuilding = true;
		blockBarbedWire = true;
		footprintCorners = true;
		gridCellMeters = NBZ_Limits.DEFAULT_CELL_METERS;
		notifyPlayers = true;
		onLoadError = "block";
	}

	//! Returns false while keeping the parsed object when the schema version is
	//! unknown. The caller then swaps in defaults without overwriting the file.
	bool Normalize()
	{
		if (!admins)
			admins = new array<string>;
		if (!blockedTypes)
			blockedTypes = new array<string>;
		if (!allowedTypes)
			allowedTypes = new array<string>;

		if (version != 1)
			return false;

		if (gridCellMeters < NBZ_Limits.MIN_CELL_METERS)
			gridCellMeters = NBZ_Limits.MIN_CELL_METERS;
		if (gridCellMeters > NBZ_Limits.MAX_CELL_METERS)
			gridCellMeters = NBZ_Limits.MAX_CELL_METERS;

		if (onLoadError != "open")
			onLoadError = "block";

		return true;
	}

	bool IsAdmin(string plainId)
	{
		if (!admins || plainId == "")
			return false;
		return admins.Find(plainId) >= 0;
	}
}

//! Resolved class lists. Unknown names are ignored by the caller with a log.
class NBZ_RuleSet
{
	ref array<typename> m_Blocked;
	ref array<typename> m_Allowed;

	void NBZ_RuleSet()
	{
		m_Blocked = new array<typename>;
		m_Allowed = new array<typename>;
	}

	void Clear()
	{
		m_Blocked.Clear();
		m_Allowed.Clear();
	}

	bool AddBlocked(string className)
	{
		if (className == "")
			return false;
		typename t = className.ToType();
		if (!t)
			return false;
		m_Blocked.Insert(t);
		return true;
	}

	bool AddAllowed(string className)
	{
		if (className == "")
			return false;
		typename t = className.ToType();
		if (!t)
			return false;
		m_Allowed.Insert(t);
		return true;
	}

	bool IsListedSubject(Object obj)
	{
		if (!obj)
			return false;

		if (IsAllowed(obj))
			return false;

		int i;
		for (i = 0; i < m_Blocked.Count(); i = i + 1)
		{
			typename blockedType = m_Blocked[i];
			if (blockedType && obj.IsInherited(blockedType))
				return true;
		}

		return false;
	}

	bool IsAllowed(Object obj)
	{
		if (!obj)
			return false;

		int i;
		for (i = 0; i < m_Allowed.Count(); i = i + 1)
		{
			typename allowedType = m_Allowed[i];
			if (allowedType && obj.IsInherited(allowedType))
				return true;
		}

		return false;
	}
}
