// ============================================================================
// NBZ_ModdedChatInput.c - 5_Mission
// Test consumer for the admin API (PLAN 7). Vanilla has no server-side hook
// for local chat, so the command is intercepted on the client's chat input,
// never sent as chat, and forwarded as a C2S admin RPC. The server validates
// the identity and all geometry.
// ============================================================================

class NBZ_ChatCommands
{
	static bool TryHandle(string text)
	{
		if (text == "")
			return false;

		string trimmed = text.Trim();
		if (trimmed.Length() < 4)
			return false;
		if (trimmed.Substring(0, 4) != "/nbz")
			return false;
		if (trimmed.Length() > 4 && trimmed.Substring(4, 1) != " ")
			return false;

		string rest = "";
		if (trimmed.Length() > 5)
			rest = trimmed.Substring(5, trimmed.Length() - 5);
		rest = rest.Trim();

		array<string> parts = new array<string>;
		if (rest != "")
			rest.Split(" ", parts);
		if (parts.Count() == 0)
		{
			ShowUsage();
			return true;
		}

		string command = parts[0] + "";
		command.ToLower();

		if (command == "circle")
		{
			if (parts.Count() < 2)
			{
				NBZ_ClientCache.ShowChat("NBZ usage: /nbz circle <radius>");
				return true;
			}
			float radius = parts[1].ToFloat();
			if (!(radius > 0.0) || radius > NBZ_Limits.MAX_RADIUS)
			{
				NBZ_ClientCache.ShowChat("NBZ: radius must be > 0 and <= " + NBZ_Limits.MAX_RADIUS.ToString());
				return true;
			}
			NBZ_ClientCache.SendAdminRequest(NBZ_EAdminOp.CIRCLE, radius, "");
			return true;
		}

		if (command == "rm" || command == "remove")
		{
			if (parts.Count() < 2)
			{
				NBZ_ClientCache.ShowChat("NBZ usage: /nbz rm <id>");
				return true;
			}
			string removeId = parts[1];
			if (removeId.Length() < 1 || removeId.Length() > NBZ_Limits.MAX_ID_LEN)
			{
				NBZ_ClientCache.ShowChat("NBZ: invalid id");
				return true;
			}
			NBZ_ClientCache.SendAdminRequest(NBZ_EAdminOp.REMOVE, 0.0, removeId);
			return true;
		}

		if (command == "reload")
		{
			NBZ_ClientCache.SendAdminRequest(NBZ_EAdminOp.RELOAD, 0.0, "");
			return true;
		}

		if (command == "list")
		{
			NBZ_ClientCache.SendAdminRequest(NBZ_EAdminOp.LIST, 0.0, "");
			return true;
		}

		if (command == "selftest")
		{
			NBZ_ClientCache.SendAdminRequest(NBZ_EAdminOp.SELFTEST, 0.0, "");
			return true;
		}

		ShowUsage();
		return true;
	}

	static void ShowUsage()
	{
		NBZ_ClientCache.ShowChat("NBZ: /nbz circle <r> | /nbz rm <id> | /nbz reload | /nbz list | /nbz selftest");
	}
}

modded class ChatInputMenu
{
	override bool OnChange(Widget w, int x, int y, bool finished)
	{
		if (finished && layoutRoot)
		{
			EditBoxWidget inputBox = EditBoxWidget.Cast(layoutRoot.FindAnyWidget("InputEditBoxWidget"));
			if (inputBox)
			{
				string text = inputBox.GetText();
				if (NBZ_ChatCommands.TryHandle(text))
				{
					Close();
					return true;
				}
			}
		}

		return super.OnChange(w, x, y, finished);
	}
}
