// ============================================================================
// NBZ_ZoneManager.c - 4_World
// Server-authoritative singleton: settings, zones, validation, persistence,
// revision publishing, snapshot RPC and the admin API.
// ============================================================================

class NBZ_ZoneManager
{
	static ref NBZ_ZoneManager s_Instance;

	protected ref NBZ_Settings m_Settings;
	protected ref NBZ_RuleSet m_Rules;
	protected ref array<ref NBZ_Zone> m_Zones;
	protected ref NBZ_ZoneIndex m_Index;

	protected int m_Revision;
	protected bool m_BlockAll;
	protected bool m_Initialized;

	protected string m_World;
	protected float m_WorldSize;
	protected string m_DirPath;
	protected string m_ZonesPath;
	protected string m_BackupPath;
	protected string m_TmpPath;
	protected string m_SettingsPath;

	protected ref map<string, int> m_LastNotify;
	protected ref map<string, int> m_LastAdminRequest;
	protected ref map<string, int> m_LastSyncRequest;
	protected int m_AutoIdCounter;

	// ------------------------------------------------------------------
	// Lifecycle
	// ------------------------------------------------------------------
	static void Create()
	{
		if (!s_Instance)
			s_Instance = new NBZ_ZoneManager;
	}

	static NBZ_ZoneManager Get()
	{
		return s_Instance;
	}

	static void Destroy()
	{
		s_Instance = null;
	}

	protected void NBZ_ZoneManager()
	{
		m_Settings = new NBZ_Settings;
		m_Rules = new NBZ_RuleSet;
		m_Zones = new array<ref NBZ_Zone>;
		m_Index = new NBZ_ZoneIndex;
		m_LastNotify = new map<string, int>;
		m_LastAdminRequest = new map<string, int>;
		m_LastSyncRequest = new map<string, int>;
		m_World = "unknown";
		m_WorldSize = 15360.0;
		m_Revision = 0;
		m_BlockAll = false;
		m_Initialized = false;
	}

	void Init()
	{
		if (m_Initialized)
			return;

		m_World = g_Game.GetWorldName();
		if (m_World == "")
			m_World = "unknown";

		World world = g_Game.GetWorld();
		if (world)
			m_WorldSize = world.GetWorldSize();
		if (!(m_WorldSize > 0.0))
			m_WorldSize = 15360.0;

		m_DirPath = "$profile:NoBuildZone";
		m_ZonesPath = m_DirPath + "/zones_" + m_World + ".json";
		m_BackupPath = m_ZonesPath + ".bak";
		m_TmpPath = m_ZonesPath + ".tmp";
		m_SettingsPath = m_DirPath + "/settings.json";

		EnsureDirectory();
		LoadSettings();
		LoadZonesInitial();

		m_Initialized = true;
		NBZ_Log.Info("manager ready: world=" + m_World + " revision=" + m_Revision.ToString() + " blockAll=" + NBZ_Log.BoolText(m_BlockAll));
	}

	protected void EnsureDirectory()
	{
		if (!FileExist(m_DirPath))
		{
			if (!MakeDirectory(m_DirPath))
				NBZ_Log.Error("cannot create profile directory " + m_DirPath);
		}
	}

	// ------------------------------------------------------------------
	// Queries used by hooks
	// ------------------------------------------------------------------
	NBZ_Settings GetSettings()
	{
		return m_Settings;
	}

	NBZ_RuleSet GetRules()
	{
		return m_Rules;
	}

	NBZ_ZoneIndex GetIndex()
	{
		return m_Index;
	}

	array<ref NBZ_Zone> GetZones()
	{
		return m_Zones;
	}

	int GetRevision()
	{
		return m_Revision;
	}

	bool IsBlockAll()
	{
		return m_BlockAll;
	}

	string GetWorldName()
	{
		return m_World;
	}

	float GetWorldSize()
	{
		return m_WorldSize;
	}

	int GetGridCellMeters()
	{
		if (!m_Settings)
			return NBZ_Limits.DEFAULT_CELL_METERS;
		return m_Settings.gridCellMeters;
	}

	bool GetBlockRebuilding()
	{
		return m_Settings && m_Settings.blockRebuilding;
	}

	bool GetBlockBarbedWire()
	{
		return m_Settings && m_Settings.blockBarbedWire;
	}

	bool GetFootprintCorners()
	{
		return m_Settings && m_Settings.footprintCorners;
	}

	bool GetNotifyPlayers()
	{
		return m_Settings && m_Settings.notifyPlayers;
	}

	bool IsPositionInZone(vector pos)
	{
		if (m_BlockAll)
			return true;
		return m_Index && m_Index.IsBlocked(pos);
	}

	//! Rebuilding is a ConstructionBase, not a BaseBuildingBase: it is subject
	//! only while blockRebuilding is on, independent of blockedTypes.
	bool IsSubjectObject(Object obj)
	{
		if (!obj)
			return false;
		if (m_Rules && m_Rules.IsAllowed(obj))
			return false;
		if (obj.IsInherited(Rebuilding))
			return GetBlockRebuilding();
		ItemBase item = ItemBase.Cast(obj);
		if (item && item.IsBasebuildingKit())
			return true;
		return m_Rules && m_Rules.IsListedSubject(obj);
	}

	bool IsAllowedObject(Object obj)
	{
		return m_Rules && m_Rules.IsAllowed(obj);
	}

	bool IsDeniedSubject(Object subject, vector pos)
	{
		if (!IsSubjectObject(subject))
			return false;
		if (m_BlockAll)
			return true;
		return m_Index && m_Index.IsBlocked(pos);
	}

	bool IsDeniedRebuilding(vector pos)
	{
		if (!GetBlockRebuilding())
			return false;
		if (m_BlockAll)
			return true;
		return m_Index && m_Index.IsBlocked(pos);
	}

	bool AllowSyncRequest(PlayerIdentity identity)
	{
		if (!identity)
			return false;
		string uid = identity.GetPlainId();
		if (uid == "")
			return false;

		int now = g_Game.GetTime();
		int last = 0;
		if (m_LastSyncRequest.Contains(uid))
			last = m_LastSyncRequest.Get(uid);
		if (last > 0 && (now - last) < NBZ_Limits.SYNC_REQUEST_INTERVAL_MS)
			return false;

		m_LastSyncRequest.Set(uid, now);
		return true;
	}

	void NotifyDenied(PlayerBase player)
	{
		if (!GetNotifyPlayers())
			return;
		if (!player)
			return;

		PlayerIdentity identity = player.GetIdentity();
		if (!identity)
			return;
		string uid = identity.GetPlainId();
		if (uid == "")
			return;

		int now = g_Game.GetTime();
		int last = 0;
		if (m_LastNotify.Contains(uid))
			last = m_LastNotify.Get(uid);
		if (last > 0 && (now - last) < NBZ_Limits.NOTIFY_INTERVAL_MS)
			return;

		m_LastNotify.Set(uid, now);
		ScriptRPC rpc = new ScriptRPC();
		rpc.Send(player, NBZ_ERpc.S2C_NOTIFY_DENIED, true, identity);
	}

	void LogDeny(string context, Object subject, vector pos, PlayerBase player)
	{
		string subjectName = "null";
		if (subject)
			subjectName = subject.ClassName();

		string uid = "-";
		if (player)
		{
			PlayerIdentity identity = player.GetIdentity();
			if (identity)
				uid = identity.GetPlainId();
		}

		NBZ_Log.Info("NBZ deny " + context + " subject=" + subjectName + " pos=" + pos[0].ToString() + "," + pos[2].ToString() + " player=" + uid);
	}

	// ------------------------------------------------------------------
	// Settings
	// ------------------------------------------------------------------
	protected void LoadSettings()
	{
		NBZ_Settings settings = new NBZ_Settings;

		if (!FileExist(m_SettingsPath))
		{
			if (!SaveSettingsToDisk(settings))
				NBZ_Log.Error("cannot write default settings to " + m_SettingsPath);
			m_Settings = settings;
			BuildRules();
			return;
		}

		string error = "";
		if (!JsonFileLoader<NBZ_Settings>.LoadFile(m_SettingsPath, settings, error))
		{
			NBZ_Log.Error("settings.json failed to load, using in-memory defaults and NOT overwriting: " + error);
			settings = new NBZ_Settings;
		}
		else if (!settings.Normalize())
		{
			NBZ_Log.Error("settings.json has unsupported version, using in-memory defaults and NOT overwriting");
			settings = new NBZ_Settings;
			settings.Normalize();
		}

		m_Settings = settings;
		BuildRules();
	}

	bool SaveSettingsToDisk(NBZ_Settings settings)
	{
		if (!settings)
			return false;
		string error = "";
		if (!JsonFileLoader<NBZ_Settings>.SaveFile(m_SettingsPath, settings, error))
		{
			NBZ_Log.Error("cannot save settings: " + error);
			return false;
		}
		return true;
	}

	protected void BuildRules()
	{
		m_Rules = new NBZ_RuleSet;
		int i;
		for (i = 0; i < m_Settings.blockedTypes.Count(); i = i + 1)
		{
			string blockedName = m_Settings.blockedTypes[i];
			if (!m_Rules.AddBlocked(blockedName))
				NBZ_Log.Warn("unknown blockedTypes entry ignored: " + blockedName);
		}
		for (i = 0; i < m_Settings.allowedTypes.Count(); i = i + 1)
		{
			string allowedName = m_Settings.allowedTypes[i];
			if (!m_Rules.AddAllowed(allowedName))
				NBZ_Log.Warn("unknown allowedTypes entry ignored: " + allowedName);
		}
	}

	// ------------------------------------------------------------------
	// Zones load / reload
	// ------------------------------------------------------------------
	protected void LoadZonesInitial()
	{
		if (!FileExist(m_ZonesPath) && FileExist(m_BackupPath))
		{
			// An interrupted save deletes the live file before copying the
			// staged one. A valid .bak is the last known good state.
			array<ref NBZ_Zone> recoveredZones;
			string recoveredError = "";
			if (ValidateFileOnDisk(m_BackupPath, recoveredZones, recoveredError))
			{
				if (CopyFile(m_BackupPath, m_ZonesPath))
				{
					NBZ_Log.Warn("zones file missing; restored last good backup " + m_BackupPath);
				}
				else
				{
					// The backup is valid; use it in memory even if the copy
					// could not restore the live file.
					NBZ_ZoneIndex recoveredIndex = new NBZ_ZoneIndex;
					recoveredIndex.Build(recoveredZones, GetGridCellMeters(), m_WorldSize);
					m_Zones = recoveredZones;
					m_Index = recoveredIndex;
					m_BlockAll = false;
					m_Revision = m_Revision + 1;
					NBZ_Log.Warn("zones file missing and backup could not be copied; using backup in memory");
					return;
				}
			}
		}

		if (!FileExist(m_ZonesPath))
		{
			if (!SeedFromPackagedDefault())
			{
				NBZ_Log.Warn("zones file missing and no packaged default for world " + m_World + ", creating an empty zone file");
				CreateEmptyZonesFile();
			}
		}

		if (TryLoadFile(m_ZonesPath, true))
			return;

		NBZ_Log.Error("zones file rejected or unreadable: " + m_ZonesPath);

		if (TryLoadFile(m_BackupPath, false))
		{
			NBZ_Log.Warn("loaded last good backup " + m_BackupPath);
			return;
		}

		m_Zones = new array<ref NBZ_Zone>;
		NBZ_ZoneIndex emptyIndex = new NBZ_ZoneIndex;
		emptyIndex.Build(m_Zones, GetGridCellMeters(), m_WorldSize);
		m_Index = emptyIndex;
		m_Revision = m_Revision + 1;

		if (m_Settings && m_Settings.onLoadError == "open")
		{
			m_BlockAll = false;
			NBZ_Log.Warn("no valid zones or backup; onLoadError=open so no zones are enforced");
		}
		else
		{
			m_BlockAll = true;
			NBZ_Log.Error("no valid zones or backup; onLoadError=block so every subject operation is denied");
		}
	}

	protected bool SeedFromPackagedDefault()
	{
		string packagedPath = "NoBuildZone/defaults/zones_" + m_World + ".json";

		string raw = "";
		if (!ReadTextFile(packagedPath, raw))
		{
			NBZ_Log.Warn("packaged default not readable at " + packagedPath);
			return false;
		}

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		string error = "";
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadData(raw, file, error))
		{
			NBZ_Log.Warn("packaged default is not valid JSON: " + error);
			return false;
		}

		int declaredZones = 0;
		if (file.zones)
			declaredZones = file.zones.Count();
		if (!NBZ_ZoneValidator.HasEnabledForEveryZone(raw, declaredZones))
		{
			NBZ_Log.Warn("packaged default rejected: a zone is missing the enabled key");
			return false;
		}

		array<ref NBZ_Zone> zones;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, zones, validationError))
		{
			NBZ_Log.Warn("packaged default rejected: " + validationError);
			return false;
		}

		if (!WriteTextFile(m_ZonesPath, raw))
		{
			NBZ_Log.Warn("cannot copy packaged default into the profile");
			return false;
		}

		NBZ_Log.Info("seeded zones file from packaged default " + packagedPath);
		return true;
	}

	protected void CreateEmptyZonesFile()
	{
		NBZ_ZonesFile file = new NBZ_ZonesFile;
		file.version = 1;
		file.world = m_World;
		file.zones = new array<ref NBZ_ZoneJson>;

		string json = "";
		string error = "";
		if (!JsonFileLoader<NBZ_ZonesFile>.MakeData(file, json, error, true))
		{
			NBZ_Log.Error("cannot serialize empty zones file: " + error);
			return;
		}

		if (!WriteTextFile(m_ZonesPath, json))
			NBZ_Log.Error("cannot write empty zones file " + m_ZonesPath);
	}

	protected bool TryLoadFile(string path, bool logRejection)
	{
		if (!FileExist(path))
		{
			if (logRejection)
				NBZ_Log.Warn("zones file not found: " + path);
			return false;
		}

		string raw = "";
		if (!ReadTextFile(path, raw))
			return false;

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		string error = "";
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadData(raw, file, error))
		{
			if (logRejection)
				NBZ_Log.Error("cannot parse " + path + ": " + error);
			return false;
		}

		int declaredZones = 0;
		if (file.zones)
			declaredZones = file.zones.Count();
		if (!NBZ_ZoneValidator.HasEnabledForEveryZone(raw, declaredZones))
		{
			if (logRejection)
				NBZ_Log.Error("validation failed for " + path + ": a zone is missing the enabled key");
			return false;
		}

		array<ref NBZ_Zone> zones;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, zones, validationError))
		{
			if (logRejection)
				NBZ_Log.Error("validation failed for " + path + ": " + validationError);
			return false;
		}

		int startMs = g_Game.GetTime();
		NBZ_ZoneIndex index = new NBZ_ZoneIndex;
		index.Build(zones, GetGridCellMeters(), m_WorldSize);
		int elapsedMs = g_Game.GetTime() - startMs;

		m_Zones = zones;
		m_Index = index;
		m_BlockAll = false;
		m_Revision = m_Revision + 1;

		if (logRejection)
			NBZ_Log.Info("zones loaded: " + zones.Count().ToString() + " zones, revision " + m_Revision.ToString() + ", " + elapsedMs.ToString() + " ms");

		return true;
	}

	bool Reload()
	{
		if (!FileExist(m_ZonesPath))
		{
			NBZ_Log.Error("reload failed: zones file missing, keeping active revision " + m_Revision.ToString());
			return false;
		}

		string raw = "";
		if (!ReadTextFile(m_ZonesPath, raw))
		{
			NBZ_Log.Error("reload failed: cannot read zones file, keeping active revision " + m_Revision.ToString());
			return false;
		}

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		string error = "";
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadData(raw, file, error))
		{
			NBZ_Log.Error("reload failed: " + error + ", keeping active revision " + m_Revision.ToString());
			return false;
		}

		int declaredZones = 0;
		if (file.zones)
			declaredZones = file.zones.Count();
		if (!NBZ_ZoneValidator.HasEnabledForEveryZone(raw, declaredZones))
		{
			NBZ_Log.Error("reload failed: a zone is missing the enabled key, keeping active revision " + m_Revision.ToString());
			return false;
		}

		array<ref NBZ_Zone> zones;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, zones, validationError))
		{
			NBZ_Log.Error("reload failed: " + validationError + ", keeping active revision " + m_Revision.ToString());
			return false;
		}

		NBZ_ZoneIndex index = new NBZ_ZoneIndex;
		index.Build(zones, GetGridCellMeters(), m_WorldSize);

		m_Zones = zones;
		m_Index = index;
		m_BlockAll = false;
		m_Revision = m_Revision + 1;

		NBZ_Log.Info("zones reloaded: " + zones.Count().ToString() + " zones, revision " + m_Revision.ToString());
		BroadcastSnapshot();
		return true;
	}

	// ------------------------------------------------------------------
	// File helpers
	// ------------------------------------------------------------------
	static bool ReadTextFile(string path, out string content)
	{
		content = "";
		FileHandle handle = OpenFile(path, FileMode.READ);
		if (!handle)
			return false;

		int readBytes = ReadFile(handle, content, NBZ_Limits.MAX_FILE_BYTES);
		CloseFile(handle);
		if (readBytes <= 0)
			return false;
		return true;
	}

	static bool WriteTextFile(string path, string content)
	{
		FileHandle handle = OpenFile(path, FileMode.WRITE);
		if (!handle)
			return false;
		FPrint(handle, content);
		CloseFile(handle);
		return true;
	}

	protected bool ValidateFileOnDisk(string path, out array<ref NBZ_Zone> zones, out string error)
	{
		zones = null;
		error = "";
		string raw = "";
		if (!ReadTextFile(path, raw))
		{
			error = "file is unreadable";
			return false;
		}

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadData(raw, file, error))
			return false;

		int declaredZones = 0;
		if (file.zones)
			declaredZones = file.zones.Count();
		if (!NBZ_ZoneValidator.HasEnabledForEveryZone(raw, declaredZones))
		{
			error = "a zone is missing the enabled key";
			return false;
		}

		return NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, zones, error);
	}

	// ------------------------------------------------------------------
	// Persistence
	// ------------------------------------------------------------------
	protected NBZ_ZonesFile FileFromRuntime(array<ref NBZ_Zone> zones)
	{
		NBZ_ZonesFile file = new NBZ_ZonesFile;
		file.version = 1;
		file.world = m_World;
		file.zones = new array<ref NBZ_ZoneJson>;

		int i;
		for (i = 0; i < zones.Count(); i = i + 1)
			file.zones.Insert(ZoneToJson(zones[i]));

		return file;
	}

	protected NBZ_ZoneJson ZoneToJson(NBZ_Zone zone)
	{
		NBZ_ZoneJson jsonZone = new NBZ_ZoneJson;
		jsonZone.id = zone.id;
		jsonZone.name = zone.name;
		jsonZone.enabled = zone.enabled;
		jsonZone.radius = zone.radius;
		jsonZone.width = zone.width;
		jsonZone.center = new array<float>;
		jsonZone.points = new array<ref array<float>>;

		if (zone.shape == NBZ_EShape.CIRCLE)
		{
			jsonZone.shape = "circle";
			jsonZone.center.Insert(zone.center[0]);
			jsonZone.center.Insert(zone.center[2]);
			return jsonZone;
		}

		if (zone.shape == NBZ_EShape.POLYLINE)
			jsonZone.shape = "polyline";
		else
			jsonZone.shape = "polygon";

		int i;
		for (i = 0; i < zone.points.Count(); i = i + 1)
		{
			vector p = zone.points[i];
			array<float> point = new array<float>;
			point.Insert(p[0]);
			point.Insert(p[2]);
			jsonZone.points.Insert(point);
		}
		return jsonZone;
	}

	protected bool PersistZones(array<ref NBZ_Zone> zones, out string error)
	{
		error = "";

		NBZ_ZonesFile file = FileFromRuntime(zones);
		string json = "";
		if (!JsonFileLoader<NBZ_ZonesFile>.MakeData(file, json, error, true))
			return false;

		if (json.Length() > NBZ_Limits.MAX_FILE_BYTES)
		{
			error = "serialized file is too large";
			return false;
		}

		if (!WriteTextFile(m_TmpPath, json))
		{
			error = "cannot write " + m_TmpPath;
			return false;
		}

		// Re-read and validate the staged file before touching the live one.
		string stagedError = "";
		NBZ_ZonesFile staged = new NBZ_ZonesFile;
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadFile(m_TmpPath, staged, stagedError))
		{
			error = "staged file is unreadable: " + stagedError;
			DeleteFile(m_TmpPath);
			return false;
		}

		array<ref NBZ_Zone> stagedZones;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(staged, m_World, m_WorldSize, stagedZones, validationError))
		{
			error = "staged file is invalid: " + validationError;
			DeleteFile(m_TmpPath);
			return false;
		}

		if (FileExist(m_ZonesPath))
		{
			array<ref NBZ_Zone> currentZones;
			string currentError = "";
			bool currentValid = ValidateFileOnDisk(m_ZonesPath, currentZones, currentError);
			if (currentValid)
			{
				if (FileExist(m_BackupPath))
					DeleteFile(m_BackupPath);
				if (!CopyFile(m_ZonesPath, m_BackupPath))
				{
					error = "cannot create backup " + m_BackupPath;
					DeleteFile(m_TmpPath);
					return false;
				}
			}
			else
			{
				// Keep the last good .bak instead of replacing it with a
				// known-corrupt live file (boot may have come from .bak).
				NBZ_Log.Warn("current zones file is invalid; keeping the existing backup");
			}
			DeleteFile(m_ZonesPath);
		}

		if (!CopyFile(m_TmpPath, m_ZonesPath))
		{
			if (FileExist(m_BackupPath))
				CopyFile(m_BackupPath, m_ZonesPath);
			error = "cannot replace zones file";
			DeleteFile(m_TmpPath);
			return false;
		}

		string finalError = "";
		NBZ_ZonesFile finalFile = new NBZ_ZonesFile;
		if (!JsonFileLoader<NBZ_ZonesFile>.LoadFile(m_ZonesPath, finalFile, finalError))
		{
			if (FileExist(m_BackupPath))
				CopyFile(m_BackupPath, m_ZonesPath);
			error = "final file is unreadable after save: " + finalError;
			DeleteFile(m_TmpPath);
			return false;
		}

		DeleteFile(m_TmpPath);
		return true;
	}

	// ------------------------------------------------------------------
	// Admin API
	// ------------------------------------------------------------------
	void HandleAdminRPC(PlayerBase player, PlayerIdentity sender, ParamsReadContext ctx)
	{
		int op;
		if (!ctx.Read(op))
			return;
		int requestId;
		if (!ctx.Read(requestId))
			return;

		if (!sender || !m_Settings || !m_Settings.IsAdmin(sender.GetPlainId()))
		{
			SendAdminResult(player, requestId, false, "not an admin", m_Revision);
			return;
		}

		string uid = sender.GetPlainId();
		int now = g_Game.GetTime();
		int last = 0;
		if (m_LastAdminRequest.Contains(uid))
			last = m_LastAdminRequest.Get(uid);
		if (last > 0 && (now - last) < NBZ_Limits.ADMIN_MIN_INTERVAL_MS)
		{
			SendAdminResult(player, requestId, false, "throttled", m_Revision);
			return;
		}
		m_LastAdminRequest.Set(uid, now);

		if (op == NBZ_EAdminOp.UPSERT)
		{
			NBZ_ZoneJson zone;
			if (!ReadZoneJson(ctx, zone))
			{
				SendAdminResult(player, requestId, false, "malformed zone request", m_Revision);
				return;
			}
			UpsertZone(zone, player, requestId);
			return;
		}

		if (op == NBZ_EAdminOp.REMOVE)
		{
			string removeId;
			if (!ctx.Read(removeId))
			{
				SendAdminResult(player, requestId, false, "malformed remove request", m_Revision);
				return;
			}
			if (removeId == "" || removeId.Length() > NBZ_Limits.MAX_ID_LEN)
			{
				SendAdminResult(player, requestId, false, "malformed remove request", m_Revision);
				return;
			}
			RemoveZone(removeId, player, requestId);
			return;
		}

		if (op == NBZ_EAdminOp.RELOAD)
		{
			if (Reload())
				SendAdminResult(player, requestId, true, "reloaded: " + m_Zones.Count().ToString() + " zones, revision " + m_Revision.ToString(), m_Revision);
			else
				SendAdminResult(player, requestId, false, "reload failed, active revision kept", m_Revision);
			return;
		}

		if (op == NBZ_EAdminOp.LIST)
		{
			SendAdminResult(player, requestId, true, BuildZoneListMessage(), m_Revision);
			return;
		}

		if (op == NBZ_EAdminOp.CIRCLE)
		{
			float radius;
			if (!ctx.Read(radius))
			{
				SendAdminResult(player, requestId, false, "malformed circle request", m_Revision);
				return;
			}
			if (!(radius > 0.0) || radius > NBZ_Limits.MAX_RADIUS)
			{
				SendAdminResult(player, requestId, false, "radius must be > 0 and <= " + NBZ_Limits.MAX_RADIUS.ToString(), m_Revision);
				return;
			}

			vector playerPos = player.GetPosition();
			NBZ_ZoneJson circle = new NBZ_ZoneJson;
			circle.id = MakeAutoId();
			circle.name = "Admin circle";
			circle.enabled = true;
			circle.shape = "circle";
			circle.center = new array<float>;
			circle.points = new array<ref array<float>>;
			circle.center.Insert(playerPos[0]);
			circle.center.Insert(playerPos[2]);
			circle.radius = radius;
			UpsertZone(circle, player, requestId);
			return;
		}

		if (op == NBZ_EAdminOp.SELFTEST)
		{
			RunSelfTest(player, requestId);
			return;
		}

		SendAdminResult(player, requestId, false, "unknown op " + op.ToString(), m_Revision);
	}

	protected bool ReadZoneJson(ParamsReadContext ctx, out NBZ_ZoneJson zone)
	{
		zone = null;

		string id;
		if (!ctx.Read(id))
			return false;
		if (id.Length() < 1 || id.Length() > NBZ_Limits.MAX_ID_LEN)
			return false;

		string name;
		if (!ctx.Read(name))
			return false;
		if (name.Length() > NBZ_Limits.MAX_NAME_LEN)
			return false;

		bool enabled;
		if (!ctx.Read(enabled))
			return false;

		int shape;
		if (!ctx.Read(shape))
			return false;

		vector center;
		if (!ctx.Read(center))
			return false;

		float radius;
		if (!ctx.Read(radius))
			return false;
		float width;
		if (!ctx.Read(width))
			return false;

		int pointCount;
		if (!ctx.Read(pointCount))
			return false;
		if (pointCount < 0 || pointCount > NBZ_Limits.ADMIN_MAX_POINTS)
			return false;

		int estimatedBytes = id.Length() + name.Length() + 48 + (pointCount * 8);
		if (estimatedBytes > NBZ_Limits.ADMIN_MAX_BYTES)
			return false;

		NBZ_ZoneJson parsed = new NBZ_ZoneJson;
		parsed.id = id;
		parsed.name = name;
		parsed.enabled = enabled;
		parsed.radius = radius;
		parsed.width = width;
		parsed.center = new array<float>;
		parsed.points = new array<ref array<float>>;
		parsed.center.Insert(center[0]);
		parsed.center.Insert(center[2]);

		if (shape == NBZ_EShape.CIRCLE)
			parsed.shape = "circle";
		else if (shape == NBZ_EShape.POLYLINE)
			parsed.shape = "polyline";
		else if (shape == NBZ_EShape.POLYGON)
			parsed.shape = "polygon";
		else
			return false;

		int i;
		for (i = 0; i < pointCount; i = i + 1)
		{
			float px;
			if (!ctx.Read(px))
				return false;
			float pz;
			if (!ctx.Read(pz))
				return false;
			array<float> point = new array<float>;
			point.Insert(px);
			point.Insert(pz);
			parsed.points.Insert(point);
		}

		zone = parsed;
		return true;
	}

	protected void UpsertZone(NBZ_ZoneJson zone, PlayerBase player, int requestId)
	{
		array<ref NBZ_ZoneJson> jsonZones = new array<ref NBZ_ZoneJson>;
		int i;
		for (i = 0; i < m_Zones.Count(); i = i + 1)
			jsonZones.Insert(ZoneToJson(m_Zones[i]));

		int found = -1;
		for (i = 0; i < jsonZones.Count(); i = i + 1)
		{
			if (jsonZones[i].id == zone.id)
			{
				found = i;
				break;
			}
		}

		if (found >= 0)
			jsonZones[found] = zone;
		else
			jsonZones.Insert(zone);

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		file.version = 1;
		file.world = m_World;
		file.zones = jsonZones;

		array<ref NBZ_Zone> candidate;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, candidate, validationError))
		{
			SendAdminResult(player, requestId, false, "invalid zone: " + validationError, m_Revision);
			return;
		}

		string saveError = "";
		if (!PersistZones(candidate, saveError))
		{
			SendAdminResult(player, requestId, false, "save failed: " + saveError, m_Revision);
			return;
		}

		NBZ_ZoneIndex newIndex = new NBZ_ZoneIndex;
		newIndex.Build(candidate, GetGridCellMeters(), m_WorldSize);

		m_Zones = candidate;
		m_Index = newIndex;
		m_BlockAll = false;
		m_Revision = m_Revision + 1;

		NBZ_Log.Info("zone upserted: " + zone.id + ", revision " + m_Revision.ToString());
		BroadcastSnapshot();
		SendAdminResult(player, requestId, true, "saved " + zone.id + ", revision " + m_Revision.ToString(), m_Revision);
	}

	protected void RemoveZone(string removeId, PlayerBase player, int requestId)
	{
		array<ref NBZ_ZoneJson> jsonZones = new array<ref NBZ_ZoneJson>;
		int i;
		bool removed = false;
		for (i = 0; i < m_Zones.Count(); i = i + 1)
		{
			if (m_Zones[i].id == removeId)
			{
				removed = true;
				continue;
			}
			jsonZones.Insert(ZoneToJson(m_Zones[i]));
		}

		if (!removed)
		{
			SendAdminResult(player, requestId, false, "zone not found: " + removeId, m_Revision);
			return;
		}

		NBZ_ZonesFile file = new NBZ_ZonesFile;
		file.version = 1;
		file.world = m_World;
		file.zones = jsonZones;

		array<ref NBZ_Zone> candidate;
		string validationError = "";
		if (!NBZ_ZoneValidator.BuildRuntime(file, m_World, m_WorldSize, candidate, validationError))
		{
			SendAdminResult(player, requestId, false, "resulting file invalid: " + validationError, m_Revision);
			return;
		}

		string saveError = "";
		if (!PersistZones(candidate, saveError))
		{
			SendAdminResult(player, requestId, false, "save failed: " + saveError, m_Revision);
			return;
		}

		NBZ_ZoneIndex newIndex = new NBZ_ZoneIndex;
		newIndex.Build(candidate, GetGridCellMeters(), m_WorldSize);

		m_Zones = candidate;
		m_Index = newIndex;
		m_BlockAll = false;
		m_Revision = m_Revision + 1;

		NBZ_Log.Info("zone removed: " + removeId + ", revision " + m_Revision.ToString());
		BroadcastSnapshot();
		SendAdminResult(player, requestId, true, "removed " + removeId + ", revision " + m_Revision.ToString(), m_Revision);
	}

	protected string BuildZoneListMessage()
	{
		if (m_Zones.Count() == 0)
			return "no zones (revision " + m_Revision.ToString() + ")";

		string message = "revision " + m_Revision.ToString() + ": ";
		int i;
		for (i = 0; i < m_Zones.Count(); i = i + 1)
		{
			NBZ_Zone zone = m_Zones[i];
			if (i > 0)
				message = message + " | ";
			message = message + zone.id + " " + zone.name + " [enabled=" + NBZ_Log.BoolText(zone.enabled) + "]";
			if (message.Length() > 3500)
			{
				message = message.Substring(0, 3500) + " ...";
				break;
			}
		}
		return message;
	}

	protected string MakeAutoId()
	{
		while (true)
		{
			m_AutoIdCounter = m_AutoIdCounter + 1;
			string candidate = "auto" + m_AutoIdCounter.ToString();
			bool used = false;
			int i;
			for (i = 0; i < m_Zones.Count(); i = i + 1)
			{
				if (m_Zones[i].id == candidate)
				{
					used = true;
					break;
				}
			}
			if (!used)
				return candidate;
		}
		return "auto";
	}

	protected void SendAdminResult(PlayerBase player, int requestId, bool ok, string message, int revision)
	{
		if (!player)
			return;
		PlayerIdentity identity = player.GetIdentity();
		if (!identity)
			return;

		ScriptRPC rpc = new ScriptRPC();
		rpc.Write(requestId);
		rpc.Write(ok);
		rpc.Write(message);
		rpc.Write(revision);
		rpc.Send(player, NBZ_ERpc.S2C_ADMIN_RESULT, true, identity);
	}

	// ------------------------------------------------------------------
	// Client sync
	// ------------------------------------------------------------------
	void BroadcastSnapshot()
	{
		array<Man> players = new array<Man>;
		g_Game.GetPlayers(players);
		int i;
		for (i = 0; i < players.Count(); i = i + 1)
		{
			PlayerBase player = PlayerBase.Cast(players[i]);
			if (player)
				SendSnapshot(player, player.GetIdentity());
		}
	}

	void SendSnapshot(PlayerBase player, PlayerIdentity identity)
	{
		if (!player || !identity || !m_Initialized)
			return;

		array<int> chunkStarts = new array<int>;
		array<int> chunkCounts = new array<int>;

		int i = 0;
		int zoneCount = m_Zones.Count();
		while (i < zoneCount)
		{
			int start = i;
			int bytes = 0;
			int count = 0;
			while (i < zoneCount && count < NBZ_Limits.CHUNK_MAX_ZONES)
			{
				int zoneBytes = m_Zones[i].EstimateWireBytes();
				if (count > 0 && (bytes + zoneBytes) > NBZ_Limits.CHUNK_MAX_BYTES)
					break;
				bytes = bytes + zoneBytes;
				count = count + 1;
				i = i + 1;
			}
			chunkStarts.Insert(start);
			chunkCounts.Insert(count);
		}

		ScriptRPC begin = new ScriptRPC();
		begin.Write((int)NBZ_Limits.PROTOCOL);
		begin.Write(m_World);
		begin.Write(m_Revision);
		begin.Write(m_BlockAll);
		begin.Write(chunkStarts.Count());
		WriteSettings(begin);
		begin.Send(player, NBZ_ERpc.S2C_SNAPSHOT_BEGIN, true, identity);

		int c;
		for (c = 0; c < chunkStarts.Count(); c = c + 1)
		{
			ScriptRPC chunk = new ScriptRPC();
			chunk.Write(m_Revision);
			chunk.Write(chunkStarts[c]);
			chunk.Write(chunkCounts[c]);
			int j;
			for (j = 0; j < chunkCounts[c]; j = j + 1)
				WriteZone(chunk, m_Zones[chunkStarts[c] + j]);
			chunk.Send(player, NBZ_ERpc.S2C_SNAPSHOT_CHUNK, true, identity);
		}

		ScriptRPC end = new ScriptRPC();
		end.Write(m_Revision);
		end.Write(zoneCount);
		end.Send(player, NBZ_ERpc.S2C_SNAPSHOT_END, true, identity);
	}

	protected void WriteSettings(ScriptRPC rpc)
	{
		rpc.Write(m_Settings.blockRebuilding);
		rpc.Write(m_Settings.blockBarbedWire);
		rpc.Write(m_Settings.footprintCorners);
		rpc.Write(m_Settings.gridCellMeters);
		rpc.Write(m_Settings.notifyPlayers);

		rpc.Write(m_Settings.blockedTypes.Count());
		int i;
		for (i = 0; i < m_Settings.blockedTypes.Count(); i = i + 1)
			rpc.Write(m_Settings.blockedTypes[i]);

		rpc.Write(m_Settings.allowedTypes.Count());
		for (i = 0; i < m_Settings.allowedTypes.Count(); i = i + 1)
			rpc.Write(m_Settings.allowedTypes[i]);
	}

	protected void WriteZone(ScriptRPC rpc, NBZ_Zone zone)
	{
		rpc.Write(zone.id);
		rpc.Write(zone.name);
		rpc.Write(zone.enabled);
		rpc.Write(zone.shape);
		rpc.Write(zone.center);
		rpc.Write(zone.radius);
		rpc.Write(zone.width);
		rpc.Write(zone.points.Count());
		int i;
		for (i = 0; i < zone.points.Count(); i = i + 1)
		{
			vector p = zone.points[i];
			rpc.Write(p[0]);
			rpc.Write(p[2]);
		}
	}

	// ------------------------------------------------------------------
	// Diag self-test (PLAN 10)
	// ------------------------------------------------------------------
	protected void RunSelfTest(PlayerBase player, int requestId)
	{
		if (!m_Index)
		{
			SendAdminResult(player, requestId, false, "index not ready", m_Revision);
			return;
		}

		int randomQueries = 10000;
		int randomStart = g_Game.GetTime();
		int randomHits = 0;
		int i;
		for (i = 0; i < randomQueries; i = i + 1)
		{
			float x = Math.RandomFloat(0.0, m_WorldSize);
			float z = Math.RandomFloat(0.0, m_WorldSize);
			if (m_Index.IsBlocked(Vector(x, 0.0, z)))
				randomHits = randomHits + 1;
		}
		int randomMs = g_Game.GetTime() - randomStart;

		int boundaryQueries = 10000;
		int boundaryHits = 0;
		int boundaryCount = 0;
		int boundaryStart = g_Game.GetTime();
		int zoneIndex = 0;
		int sampleIndex = 0;
		while (boundaryCount < boundaryQueries && m_Zones.Count() > 0)
		{
			NBZ_Zone zone = m_Zones[zoneIndex % m_Zones.Count()];
			if (zone)
			{
				vector sample = zone.GetBoundarySample(sampleIndex);
				float jitterX = Math.RandomFloat(-2.0, 2.0);
				float jitterZ = Math.RandomFloat(-2.0, 2.0);
				sample[0] = sample[0] + jitterX;
				sample[2] = sample[2] + jitterZ;
				if (m_Index.IsBlocked(sample))
					boundaryHits = boundaryHits + 1;
			}
			boundaryCount = boundaryCount + 1;
			sampleIndex = sampleIndex + 1;
			if (sampleIndex >= 16)
			{
				sampleIndex = 0;
				zoneIndex = zoneIndex + 1;
			}
		}
		int boundaryMs = g_Game.GetTime() - boundaryStart;

		float randomUs = 0.0;
		if (randomQueries > 0)
			randomUs = (randomMs * 1000.0) / randomQueries;
		float boundaryUs = 0.0;
		if (boundaryQueries > 0)
			boundaryUs = (boundaryMs * 1000.0) / boundaryQueries;

		string message = "selftest random=" + randomMs.ToString() + "ms (" + randomUs.ToString() + "us/q, " + randomHits.ToString() + " hits), boundary=" + boundaryMs.ToString() + "ms (" + boundaryUs.ToString() + "us/q, " + boundaryHits.ToString() + " hits)";
		NBZ_Log.Info("NBZ selftest: " + message);
		SendAdminResult(player, requestId, true, message, m_Revision);
	}
}
