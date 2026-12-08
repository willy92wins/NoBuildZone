// ============================================================================
// NBZ_ModdedConstruction.c - 4_World/modded
// H10: backstop for direct BuildPartServerEx calls from other mods.
// player == null (map rebuilding spawner) is always left untouched.
// ============================================================================

modded class Construction
{
	override void BuildPartServerEx(Man player, string part_name, int action_id)
	{
		if (g_Game.IsDedicatedServer() && player != null && m_EntityParent)
		{
			vector pos = m_EntityParent.GetPosition();
			if (NBZ_Gate.DenyConstruction(this, m_EntityParent, pos))
			{
				PlayerBase playerBase = PlayerBase.Cast(player);
				NBZ_Gate.LogDeny("construction-build-backstop", m_EntityParent, pos, playerBase);
				NBZ_Gate.Notify(playerBase);
				return;
			}
		}

		super.BuildPartServerEx(player, part_name, action_id);
	}
}

modded class Rebuilding
{
	override void BuildPartServerEx(Man player, string part_name, int action_id)
	{
		if (g_Game.IsDedicatedServer() && player != null && m_EntityParent)
		{
			vector pos = m_EntityParent.GetPosition();
			if (NBZ_Gate.DenyConstruction(this, m_EntityParent, pos))
			{
				PlayerBase playerBase = PlayerBase.Cast(player);
				NBZ_Gate.LogDeny("rebuilding-build-backstop", m_EntityParent, pos, playerBase);
				NBZ_Gate.Notify(playerBase);
				return;
			}
		}

		super.BuildPartServerEx(player, part_name, action_id);
	}
}
