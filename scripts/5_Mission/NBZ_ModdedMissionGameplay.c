// ============================================================================
// NBZ_ModdedMissionGameplay.c - 5_Mission
// The client mirror must not carry a revision across a client/server restart;
// a fresh mission starts with no zones until the server snapshot arrives.
// ============================================================================

modded class MissionGameplay
{
	override void OnInit()
	{
		NBZ_ClientCache.ResetForNewSession();
		super.OnInit();
	}
}
