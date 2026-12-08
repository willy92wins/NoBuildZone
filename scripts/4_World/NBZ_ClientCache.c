// ============================================================================
// NBZ_ClientCache.c - 4_World
// Client mirror of the zone index. The server remains authoritative; this
// mirror only tints the hologram, hides actions and feeds NBZ_IsBlocked.
// ============================================================================

class NBZ_ClientCache
{
	static ref NBZ_Settings s_Settings;
	static ref NBZ_RuleSet s_Rules;
	static ref NBZ_ZoneIndex s_Index;

	static int s_Revision;
	static bool s_HasData;
	static bool s_BlockAll;
	static int s_LastSyncRequestMs;
	static int s_LastNotifyMs;
	static int s_RequestId;

	static bool s_Receiving;
	static int s_StageRevision;
	static int s_StageChunkCount;
	static int s_StageChunksReceived;
	static bool s_StageBlockAll;
	static ref NBZ_Settings s_StageSettings;
	static ref array<ref NBZ_Zone> s_StageZones;

	static void EnsureInit()
	{
		if (!s_Index)
			s_Index = new NBZ_ZoneIndex;
		if (!s_Settings)
			s_Settings = new NBZ_Settings;
		if (!s_Rules)
			s_Rules = new NBZ_RuleSet;
		if (!s_StageZones)
			s_StageZones = new array<ref NBZ_Zone>;
	}

	static bool HasData()
	{
		return s_HasData;
	}

	//! Called when a new client mission starts so a server restart with a lower
	//! revision cannot be mistaken for a stale packet.
	static void ResetForNewSession()
	{
		EnsureInit();
		s_HasData = false;
		s_Revision = 0;
		s_Receiving = false;
		s_BlockAll = false;
		s_LastSyncRequestMs = 0;
		s_LastNotifyMs = 0;
		s_StageRevision = 0;
		s_StageChunkCount = 0;
		s_StageChunksReceived = 0;
		s_StageZones = new array<ref NBZ_Zone>;
		s_StageSettings = new NBZ_Settings;
	}

	static int GetRevision()
	{
		return s_Revision;
	}

	static bool GetBlockRebuilding()
	{
		EnsureInit();
		return s_Settings.blockRebuilding;
	}

	static bool GetFootprintCorners()
	{
		EnsureInit();
		return s_Settings.footprintCorners;
	}

	static bool GetBlockBarbedWire()
	{
		EnsureInit();
		return s_Settings.blockBarbedWire;
	}

	static bool GetNotifyPlayers()
	{
		EnsureInit();
		return s_Settings.notifyPlayers;
	}

	static bool IsListedSubject(Object obj)
	{
		EnsureInit();
		return s_Rules.IsListedSubject(obj);
	}

	static bool IsAllowedObject(Object obj)
	{
		EnsureInit();
		return s_Rules.IsAllowed(obj);
	}

	static bool IsSubjectObject(Object obj)
	{
		if (!obj)
			return false;
		EnsureInit();
		if (s_Rules.IsAllowed(obj))
			return false;
		if (obj.IsInherited(Rebuilding))
			return GetBlockRebuilding();
		ItemBase item = ItemBase.Cast(obj);
		if (item && item.IsBasebuildingKit())
			return true;
		return s_Rules.IsListedSubject(obj);
	}

	static bool IsPositionInZone(vector pos)
	{
		if (!s_HasData)
			return false;
		if (s_BlockAll)
			return true;
		return s_Index && s_Index.IsBlocked(pos);
	}

	static bool IsDeniedSubject(Object subject, vector pos)
	{
		if (!s_HasData)
			return false;
		if (!IsSubjectObject(subject))
			return false;
		if (s_BlockAll)
			return true;
		return s_Index && s_Index.IsBlocked(pos);
	}

	static bool IsDeniedRebuilding(vector pos)
	{
		if (!s_HasData || !GetBlockRebuilding())
			return false;
		if (s_BlockAll)
			return true;
		return s_Index && s_Index.IsBlocked(pos);
	}

	// ------------------------------------------------------------------
	// Outgoing requests
	// ------------------------------------------------------------------
	static void RequestSyncIfNeeded()
	{
		if (g_Game.IsDedicatedServer())
			return;

		int now = g_Game.GetTime();
		if (s_LastSyncRequestMs > 0 && (now - s_LastSyncRequestMs) < NBZ_Limits.SYNC_REQUEST_INTERVAL_MS)
			return;

		PlayerBase player = PlayerBase.Cast(g_Game.GetPlayer());
		if (!player)
			return;

		s_LastSyncRequestMs = now;
		ScriptRPC rpc = new ScriptRPC();
		rpc.Send(player, NBZ_ERpc.C2S_REQUEST_SYNC, true, null);
	}

	static bool SendAdminRequest(int op, float radius, string id)
	{
		if (g_Game.IsDedicatedServer())
			return false;

		PlayerBase player = PlayerBase.Cast(g_Game.GetPlayer());
		if (!player)
			return false;

		s_RequestId = s_RequestId + 1;
		ScriptRPC rpc = new ScriptRPC();
		rpc.Write(op);
		rpc.Write(s_RequestId);

		if (op == NBZ_EAdminOp.CIRCLE)
			rpc.Write(radius);
		else if (op == NBZ_EAdminOp.REMOVE)
			rpc.Write(id);

		rpc.Send(player, NBZ_ERpc.C2S_ADMIN_REQUEST, true, null);
		return true;
	}

	// ------------------------------------------------------------------
	// Incoming RPC
	// ------------------------------------------------------------------
	static void HandleClientRPC(int rpcType, ParamsReadContext ctx)
	{
		EnsureInit();

		if (rpcType == NBZ_ERpc.S2C_SNAPSHOT_BEGIN)
		{
			HandleSnapshotBegin(ctx);
			return;
		}
		if (rpcType == NBZ_ERpc.S2C_SNAPSHOT_CHUNK)
		{
			HandleSnapshotChunk(ctx);
			return;
		}
		if (rpcType == NBZ_ERpc.S2C_SNAPSHOT_END)
		{
			HandleSnapshotEnd(ctx);
			return;
		}
		if (rpcType == NBZ_ERpc.S2C_ADMIN_RESULT)
		{
			HandleAdminResult(ctx);
			return;
		}
		if (rpcType == NBZ_ERpc.S2C_NOTIFY_DENIED)
		{
			s_LastNotifyMs = g_Game.GetTime();
			ShowChat(Widget.TranslateString("#STR_NBZ_DENIED"));
			return;
		}
	}

	static void HandleSnapshotBegin(ParamsReadContext ctx)
	{
		s_Receiving = false;

		int protocol;
		if (!ctx.Read(protocol))
			return;
		string world;
		if (!ctx.Read(world))
			return;
		int revision;
		if (!ctx.Read(revision))
			return;
		bool blockAll;
		if (!ctx.Read(blockAll))
			return;
		int chunkCount;
		if (!ctx.Read(chunkCount))
			return;

		if (protocol != NBZ_Limits.PROTOCOL)
			return;
		if (world != g_Game.GetWorldName())
			return;
		if (chunkCount < 0 || chunkCount > NBZ_Limits.MAX_ZONES)
			return;

		if (s_HasData && revision <= s_Revision)
			return;

		NBZ_Settings settings = new NBZ_Settings;
		if (!ReadSettings(ctx, settings))
			return;

		s_StageRevision = revision;
		s_StageBlockAll = blockAll;
		s_StageChunkCount = chunkCount;
		s_StageChunksReceived = 0;
		s_StageSettings = settings;
		s_StageZones = new array<ref NBZ_Zone>;
		s_Receiving = true;
	}

	static void HandleSnapshotChunk(ParamsReadContext ctx)
	{
		int revision;
		if (!ctx.Read(revision))
			return;
		int startIndex;
		if (!ctx.Read(startIndex))
			return;
		int count;
		if (!ctx.Read(count))
			return;

		if (!s_Receiving || revision != s_StageRevision)
			return;
		if (startIndex != s_StageZones.Count() || count < 0 || count > NBZ_Limits.CHUNK_MAX_ZONES)
		{
			s_Receiving = false;
			RequestSyncIfNeeded();
			return;
		}

		int i;
		for (i = 0; i < count; i = i + 1)
		{
			NBZ_Zone zone;
			if (!ReadZone(ctx, zone))
			{
				s_Receiving = false;
				RequestSyncIfNeeded();
				return;
			}
			s_StageZones.Insert(zone);
		}
		s_StageChunksReceived = s_StageChunksReceived + 1;
	}

	static void HandleSnapshotEnd(ParamsReadContext ctx)
	{
		int revision;
		if (!ctx.Read(revision))
			return;
		int zoneCount;
		if (!ctx.Read(zoneCount))
			return;

		if (!s_Receiving || revision != s_StageRevision)
			return;

		if (zoneCount != s_StageZones.Count() || s_StageChunksReceived != s_StageChunkCount)
		{
			s_Receiving = false;
			RequestSyncIfNeeded();
			return;
		}

		float worldSize = 15360.0;
		World world = g_Game.GetWorld();
		if (world)
			worldSize = world.GetWorldSize();

		int cellMeters = NBZ_Limits.DEFAULT_CELL_METERS;
		if (s_StageSettings)
			cellMeters = s_StageSettings.gridCellMeters;

		NBZ_ZoneIndex newIndex = new NBZ_ZoneIndex;
		newIndex.Build(s_StageZones, cellMeters, worldSize);

		s_Settings = s_StageSettings;
		BuildRules(s_Settings);
		s_Index = newIndex;
		s_Revision = revision;
		s_BlockAll = s_StageBlockAll;
		s_HasData = true;
		s_Receiving = false;
		s_StageZones = new array<ref NBZ_Zone>;

		NBZ_Log.Info("client zones synced: " + zoneCount.ToString() + " zones, revision " + revision.ToString());
	}

	static void BuildRules(NBZ_Settings settings)
	{
		s_Rules = new NBZ_RuleSet;
		if (!settings)
			return;

		int i;
		for (i = 0; i < settings.blockedTypes.Count(); i = i + 1)
		{
			if (!s_Rules.AddBlocked(settings.blockedTypes[i]))
				NBZ_Log.Warn("client: unknown blockedTypes entry ignored: " + settings.blockedTypes[i]);
		}
		for (i = 0; i < settings.allowedTypes.Count(); i = i + 1)
		{
			if (!s_Rules.AddAllowed(settings.allowedTypes[i]))
				NBZ_Log.Warn("client: unknown allowedTypes entry ignored: " + settings.allowedTypes[i]);
		}
	}

	static bool ReadSettings(ParamsReadContext ctx, NBZ_Settings settings)
	{
		bool blockRebuilding;
		if (!ctx.Read(blockRebuilding))
			return false;
		bool blockBarbedWire;
		if (!ctx.Read(blockBarbedWire))
			return false;
		bool footprintCorners;
		if (!ctx.Read(footprintCorners))
			return false;
		int gridCellMeters;
		if (!ctx.Read(gridCellMeters))
			return false;
		bool notifyPlayers;
		if (!ctx.Read(notifyPlayers))
			return false;

		settings.blockRebuilding = blockRebuilding;
		settings.blockBarbedWire = blockBarbedWire;
		settings.footprintCorners = footprintCorners;
		settings.gridCellMeters = gridCellMeters;
		settings.notifyPlayers = notifyPlayers;
		settings.blockedTypes = new array<string>;
		settings.allowedTypes = new array<string>;

		int blockedCount;
		if (!ctx.Read(blockedCount))
			return false;
		if (blockedCount < 0 || blockedCount > 256)
			return false;
		int i;
		for (i = 0; i < blockedCount; i = i + 1)
		{
			string blockedName;
			if (!ctx.Read(blockedName))
				return false;
			settings.blockedTypes.Insert(blockedName);
		}

		int allowedCount;
		if (!ctx.Read(allowedCount))
			return false;
		if (allowedCount < 0 || allowedCount > 256)
			return false;
		for (i = 0; i < allowedCount; i = i + 1)
		{
			string allowedName;
			if (!ctx.Read(allowedName))
				return false;
			settings.allowedTypes.Insert(allowedName);
		}

		return true;
	}

	static bool ReadZone(ParamsReadContext ctx, out NBZ_Zone zone)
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
		if (pointCount < 0 || pointCount > NBZ_Limits.MAX_VERTICES)
			return false;

		if (shape == NBZ_EShape.CIRCLE)
		{
			if (pointCount != 0 || !(radius > 0.0) || radius > NBZ_Limits.MAX_RADIUS)
				return false;
		}
		else if (shape == NBZ_EShape.POLYLINE)
		{
			if (pointCount < 2 || !(width > 0.0) || width > NBZ_Limits.MAX_RADIUS)
				return false;
		}
		else if (shape == NBZ_EShape.POLYGON)
		{
			if (pointCount < 3)
				return false;
		}
		else
		{
			return false;
		}

		array<vector> points = new array<vector>;
		int i;
		for (i = 0; i < pointCount; i = i + 1)
		{
			float px;
			if (!ctx.Read(px))
				return false;
			float pz;
			if (!ctx.Read(pz))
				return false;
			points.Insert(Vector(px, 0.0, pz));
		}

		NBZ_Zone parsed = new NBZ_Zone;
		parsed.id = id;
		parsed.name = name;
		parsed.enabled = enabled;
		parsed.shape = shape;
		parsed.center = center;
		parsed.radius = radius;
		parsed.width = width;

		if (shape == NBZ_EShape.CIRCLE)
		{
			parsed.points = new array<vector>;
			parsed.flat = new array<float>;
			parsed.RecalcBounds();
		}
		else if (shape == NBZ_EShape.POLYLINE || shape == NBZ_EShape.POLYGON)
		{
			parsed.PrepareFromPoints(points);
		}
		else
		{
			return false;
		}

		zone = parsed;
		return true;
	}

	static void HandleAdminResult(ParamsReadContext ctx)
	{
		int requestId;
		if (!ctx.Read(requestId))
			return;
		bool ok;
		if (!ctx.Read(ok))
			return;
		string message;
		if (!ctx.Read(message))
			return;
		int revision;
		if (!ctx.Read(revision))
			return;

		if (message == "")
			message = "request failed";

		string prefix = "NBZ: ";
		if (!ok)
			prefix = "NBZ error: ";
		ShowChat(prefix + message);
	}

	static void ShowChat(string text)
	{
		Mission mission = g_Game.GetMission();
		if (!mission)
			return;
		mission.OnEvent(ChatMessageEventTypeID, new ChatMessageEventParams(CCDirect, "NoBuildZone", text, ""));
	}

	static void NotifyDenied()
	{
		if (!GetNotifyPlayers())
			return;
		int now = g_Game.GetTime();
		if (s_LastNotifyMs > 0 && (now - s_LastNotifyMs) < NBZ_Limits.NOTIFY_INTERVAL_MS)
			return;
		s_LastNotifyMs = now;
		ShowChat(Widget.TranslateString("#STR_NBZ_DENIED"));
	}
}
