// ============================================================================
// NBZ_ModdedMissionServer.c - 5_Mission
// Creates the manager before any world callback and pushes a snapshot to each
// client on ready/reconnect.
// ============================================================================

modded class MissionServer
{
	override void OnInit()
	{
		NBZ_ZoneManager.Create();

		super.OnInit();

		NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
		if (manager)
			manager.Init();
	}

	override void OnClientReadyEvent(PlayerIdentity identity, PlayerBase player)
	{
		super.OnClientReadyEvent(identity, player);

		NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
		if (manager)
			manager.SendSnapshot(player, identity);
	}

	override void OnClientReconnectEvent(PlayerIdentity identity, PlayerBase player)
	{
		super.OnClientReconnectEvent(identity, player);

		NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
		if (manager)
			manager.SendSnapshot(player, identity);
	}

	override void OnMissionFinish()
	{
		NBZ_ZoneManager.Destroy();
		super.OnMissionFinish();
	}
}
