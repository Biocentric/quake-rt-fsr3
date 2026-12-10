/*
Copyright (C) 2022 A. Drexler

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

// steam.c -- Steam achievements, play time and rich presence.
//
// Ported from Ironwail (A. Drexler) / vkQuake 1.35+ to vkQuake-RT for quake-rt-fsr3.
// The 2021 rerelease game code sends svc_achievement messages; this file passes them to
// Steam through the flat C API of the steam_api64.dll that ships with the user's own
// Steam copy of Quake (loaded at runtime from <Quake>/rerelease, never redistributed).
//
// Differences from vkQuake: the Steam API is used whenever the Steam copy of Quake is
// installed (vkQuake-RT runs from its own folder, not from the Steam install), there is
// no screenshot hook, and the status is kept for the console (steam_status).

#include "quakedef.h"
#include "q_ctype.h"
#include "cfgfile.h"
#include "steam.h"

#ifdef _WIN32
#include <windows.h>
#endif

/*
==============================================================================
VDF (Valve KeyValues) PARSING (from Ironwail)
==============================================================================
*/

typedef struct vdbcontext_s vdbcontext_t;
typedef void (*vdbcallback_t) (vdbcontext_t *ctx, const char *key, const char *value);

struct vdbcontext_s
{
	void		 *userdata;
	vdbcallback_t callback;
	int			  depth;
	const char	 *path[256];
};

// Parses a quoted string (potentially with escape sequences) in place
static char *VDB_ParseString (char **buf)
{
	char *ret, *write;
	while (q_isspace (**buf))
		++*buf;

	if (**buf != '"')
		return NULL;

	write = ret = ++*buf;
	for (;;)
	{
		if (!**buf) // premature end of buffer
			return NULL;

		if (**buf == '\\') // escape sequence
		{
			++*buf;
			switch (**buf)
			{
			case '\'':
				*write++ = '\'';
				break;
			case '"':
				*write++ = '"';
				break;
			case '?':
				*write++ = '\?';
				break;
			case '\\':
				*write++ = '\\';
				break;
			case 'a':
				*write++ = '\a';
				break;
			case 'b':
				*write++ = '\b';
				break;
			case 'f':
				*write++ = '\f';
				break;
			case 'n':
				*write++ = '\n';
				break;
			case 'r':
				*write++ = '\r';
				break;
			case 't':
				*write++ = '\t';
				break;
			case 'v':
				*write++ = '\v';
				break;
			default: // unsupported sequence
				return NULL;
			}
			++*buf;
			continue;
		}

		if (**buf == '"') // end of quoted string
		{
			++*buf;
			*write = '\0';
			break;
		}

		*write++ = **buf;
		++*buf;
	}

	return ret;
}

// Parses either a simple key/value pair or a node
static qboolean VDB_ParseEntry (char **buf, vdbcontext_t *ctx)
{
	char *name;

	while (q_isspace (**buf))
		++*buf;
	if (!**buf) // end of buffer
		return true;

	name = VDB_ParseString (buf);
	if (!name)
		return false;

	while (q_isspace (**buf))
		++*buf;

	if (**buf == '"') // key-value pair
	{
		char *value = VDB_ParseString (buf);
		if (!value)
			return false;
		ctx->callback (ctx, name, value);
		return true;
	}

	if (**buf == '{') // node
	{
		++*buf;
		if (ctx->depth == (int)countof (ctx->path))
			return false;
		ctx->path[ctx->depth++] = name;

		while (**buf)
		{
			while (q_isspace (**buf))
				++*buf;

			if (**buf == '}')
			{
				++*buf;
				--ctx->depth;
				break;
			}

			if (**buf == '"')
			{
				if (!VDB_ParseEntry (buf, ctx))
					return false;
				else
					continue;
			}

			if (**buf)
				return false;
		}

		return true;
	}

	return false;
}

// Parses the given buffer in place, calling the callback for each key/value pair
static qboolean VDB_Parse (char *buf, vdbcallback_t callback, void *userdata)
{
	vdbcontext_t ctx;
	ctx.userdata = userdata;
	ctx.callback = callback;
	ctx.depth = 0;

	while (*buf)
		if (!VDB_ParseEntry (&buf, &ctx))
			return false;

	return true;
}

// libraryfolders.vdf: the path of the library folder that contains the given appid
typedef struct
{
	const char *appid;
	const char *current;
	const char *result;
} libsparser_t;

static void VDB_OnLibFolderProperty (vdbcontext_t *ctx, const char *key, const char *value)
{
	libsparser_t *parser = (libsparser_t *)ctx->userdata;
	int			  idx;

	if (ctx->depth >= 2 && !q_strcasecmp (ctx->path[0], "libraryfolders") && sscanf (ctx->path[1], "%d", &idx) == 1)
	{
		if (ctx->depth == 2)
		{
			if (!strcmp (key, "path"))
				parser->current = value;
		}
		else if (ctx->depth == 3 && !strcmp (key, parser->appid) && !strcmp (ctx->path[2], "apps"))
		{
			parser->result = parser->current;
		}
	}
}

// appmanifest_<appid>.acf: the folder name under steamapps/common
typedef struct
{
	const char *result;
} acfparser_t;

static void ACF_OnManifestProperty (vdbcontext_t *ctx, const char *key, const char *value)
{
	acfparser_t *parser = (acfparser_t *)ctx->userdata;
	if (ctx->depth == 1 && !q_strcasecmp (key, "installdir") && !q_strcasecmp (ctx->path[0], "AppState"))
		parser->result = value;
}

/*
==============================================================================
STEAM INSTALL LOCATION
==============================================================================
*/

#ifdef _WIN32
static qboolean Steam_GetRegistryString (HKEY root, const wchar_t *dir, const wchar_t *keyname, char *out, size_t maxchars)
{
	LSTATUS err;
	HKEY	key;
	WCHAR	wpath[MAX_PATH + 1];
	DWORD	size, type;

	if (!maxchars)
		return false;
	*out = 0;

	err = RegOpenKeyExW (root, dir, 0, KEY_READ, &key);
	if (err != ERROR_SUCCESS)
		return false;

	// the string might not contain a terminating null character
	err = RegQueryValueExW (key, keyname, NULL, &type, NULL, &size);
	if (err != ERROR_SUCCESS || type != REG_SZ || size > sizeof (wpath) - sizeof (wpath[0]))
	{
		RegCloseKey (key);
		return false;
	}

	err = RegQueryValueExW (key, keyname, NULL, &type, (BYTE *)wpath, &size);
	RegCloseKey (key);
	if (err != ERROR_SUCCESS || type != REG_SZ)
		return false;

	wpath[size / sizeof (wpath[0])] = 0;

	if (WideCharToMultiByte (CP_UTF8, 0, wpath, -1, out, (int)maxchars, NULL, NULL) != 0)
		return true;
	*out = 0;
	return false;
}
#endif

static qboolean Steam_GetSteamDir (char *path, size_t pathsize)
{
#ifdef _WIN32
	if (Steam_GetRegistryString (HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", path, pathsize))
		return true;
	if (Steam_GetRegistryString (HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", path, pathsize))
		return true;
	return Steam_GetRegistryString (HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", path, pathsize);
#else
	const char *home = getenv ("HOME");
	return home && *home && (size_t)q_snprintf (path, pathsize, "%s/.local/share/Steam", home) < pathsize;
#endif
}

// Returns a Mem_Alloc'ed buffer with the Steam library folders config
static char *Steam_ReadLibFolders (void)
{
	static const char *const candidates[] = {"config/libraryfolders.vdf", "steamapps/libraryfolders.vdf"};
	char					 steamdir[MAX_OSPATH], path[MAX_OSPATH];
	size_t					 i;

	if (!Steam_GetSteamDir (steamdir, sizeof (steamdir)))
		return NULL;

	for (i = 0; i < countof (candidates); i++)
	{
		char *buf;
		if ((size_t)q_snprintf (path, sizeof (path), "%s/%s", steamdir, candidates[i]) >= sizeof (path))
			continue;
		buf = (char *)COM_LoadMallocFile_TextMode_OSPath (path, NULL);
		if (buf)
			return buf;
	}
	return NULL;
}

// Finds the Steam library and subdirectory for the given appid
qboolean Steam_FindGame (steamgame_t *game, int appid)
{
	char		 appidstr[32], path[MAX_OSPATH];
	char		*steamcfg, *manifest;
	libsparser_t libparser;
	acfparser_t	 acfparser;
	size_t		 liblen, sublen;
	qboolean	 ret = false;

	game->appid = appid;
	game->subdir = NULL;
	game->library[0] = 0;

	steamcfg = Steam_ReadLibFolders ();
	if (!steamcfg)
	{
		Sys_Printf ("Steam library not found.\n");
		return false;
	}

	q_snprintf (appidstr, sizeof (appidstr), "%d", appid);
	memset (&libparser, 0, sizeof (libparser));
	libparser.appid = appidstr;
	if (!VDB_Parse (steamcfg, VDB_OnLibFolderProperty, &libparser) || !libparser.result)
	{
		Sys_Printf ("Steam app %s not found in the Steam library.\n", appidstr);
		goto done_cfg;
	}

	if ((size_t)q_snprintf (path, sizeof (path), "%s/steamapps/appmanifest_%s.acf", libparser.result, appidstr) >= sizeof (path))
	{
		Sys_Printf ("ERROR: Couldn't read Steam manifest for app %s (path too long).\n", appidstr);
		goto done_cfg;
	}

	manifest = (char *)COM_LoadMallocFile_TextMode_OSPath (path, NULL);
	if (!manifest)
	{
		Sys_Printf ("ERROR: Couldn't read Steam manifest for app %s.\n", appidstr);
		goto done_cfg;
	}

	memset (&acfparser, 0, sizeof (acfparser));
	if (!VDB_Parse (manifest, ACF_OnManifestProperty, &acfparser) || !acfparser.result)
	{
		Sys_Printf ("ERROR: Couldn't parse Steam manifest for app %s.\n", appidstr);
		goto done_manifest;
	}

	liblen = strlen (libparser.result);
	sublen = strlen (acfparser.result);

	if (liblen + 1 + sublen + 1 > countof (game->library))
	{
		Sys_Printf ("ERROR: Path for Steam app %s is too long.\n", appidstr);
		goto done_manifest;
	}

	memcpy (game->library, libparser.result, liblen + 1);
	game->subdir = game->library + liblen + 1;
	memcpy (game->subdir, acfparser.result, sublen + 1);
	ret = true;

done_manifest:
	Mem_Free (manifest);
done_cfg:
	Mem_Free (steamcfg);

	return ret;
}

// Fills in the OS path where the game is installed
qboolean Steam_ResolvePath (char *path, size_t pathsize, const steamgame_t *game)
{
	return game->subdir && (size_t)q_snprintf (path, pathsize, "%s/steamapps/common/%s", game->library, game->subdir) < pathsize;
}

static qboolean Steam_GetAPILibraryPath (char *path, size_t pathsize, const steamgame_t *game)
{
#ifdef _WIN64
	char installdir[MAX_OSPATH];
	if (!Steam_ResolvePath (installdir, sizeof (installdir), game))
		return false;
	return (size_t)q_snprintf (path, pathsize, "%s/rerelease/steam_api64.dll", installdir) < pathsize;
#else
	// the rerelease ships only a 64-bit Windows steam_api
	(void)path;
	(void)pathsize;
	(void)game;
	return false;
#endif
}

/*
==============================================================================
STEAM API (from Ironwail)

Achievements and rich presence through the flat (C) API of the steam_api
library shipped with the rerelease, loaded at runtime
==============================================================================
*/

#ifdef _WIN32
#define STEAMAPI __cdecl
#else
#define STEAMAPI
#endif

// clang-format off
#define STEAMAPI_FUNCTIONS(x)\
	x(int,		SteamAPI_IsSteamRunning, (void))\
	x(int,		SteamAPI_Init, (void))\
	x(void,		SteamAPI_Shutdown, (void))\
	x(int,		SteamAPI_GetHSteamUser, (void))\
	x(int,		SteamAPI_GetHSteamPipe, (void))\
	x(void*,	SteamInternal_CreateInterface, (const char *which))\
	x(void*,	SteamAPI_ISteamClient_GetISteamFriends, (void *client, int huser, int hpipe, const char *version))\
	x(void*,	SteamAPI_ISteamClient_GetISteamUserStats, (void *client, int huser, int hpipe, const char *version))\
	x(void,		SteamAPI_ISteamFriends_ClearRichPresence, (void *friends))\
	x(int,		SteamAPI_ISteamFriends_SetRichPresence, (void *friends, const char *key, const char *val))\
	x(int,		SteamAPI_ISteamUserStats_SetAchievement, (void *userstats, const char *name))\
	x(int,		SteamAPI_ISteamUserStats_StoreStats, (void *userstats))
// clang-format on

#define STEAMAPI_CLIENT_VERSION	   "SteamClient015"
#define STEAMAPI_FRIENDS_VERSION   "SteamFriends015"
#define STEAMAPI_USERSTATS_VERSION "STEAMUSERSTATS_INTERFACE_VERSION012"

#define STEAMAPI_DECLARE_FUNCTION(ret, name, args) static ret (STEAMAPI *name##_Func) args;
STEAMAPI_FUNCTIONS (STEAMAPI_DECLARE_FUNCTION)
#undef STEAMAPI_DECLARE_FUNCTION

typedef struct
{
	void	  **address;
	const char *name;
} apifunc_t;

static const apifunc_t steamapi_funcs[] = {
#define STEAMAPI_FUNC_DEF(ret, name, args) {(void **)&name##_Func, #name},
	STEAMAPI_FUNCTIONS (STEAMAPI_FUNC_DEF)
#undef STEAMAPI_FUNC_DEF
};

static struct
{
	void	*library;
	int		 hsteamuser;
	int		 hsteampipe;
	void	*client;
	void	*friends;
	void	*userstats;
	qboolean needs_shutdown;
} steamapi;

static char steam_status[256] = "Steam: not started";

static void Steam_SetStatusText (const char *text)
{
	q_strlcpy (steam_status, text, sizeof (steam_status));
	Sys_Printf ("%s\n", text);
}

static void Steam_ClearFunctions (void)
{
	size_t i;
	for (i = 0; i < countof (steamapi_funcs); i++)
		*steamapi_funcs[i].address = NULL;
}

static qboolean Steam_InitFunctions (void)
{
	size_t i, missing;

	for (i = missing = 0; i < countof (steamapi_funcs); i++)
	{
		const apifunc_t *func = &steamapi_funcs[i];
		*func->address = SDL_LoadFunction (steamapi.library, func->name);
		if (!*func->address)
		{
			Sys_Printf ("ERROR: missing Steam API function \"%s\"\n", func->name);
			missing++;
		}
	}

	if (missing)
	{
		Steam_ClearFunctions ();
		return false;
	}

	return true;
}

static qboolean Steam_LoadLibrary (const steamgame_t *game)
{
	char dllpath[MAX_OSPATH];
	if (!Steam_GetAPILibraryPath (dllpath, sizeof (dllpath), game))
		return false;
	steamapi.library = SDL_LoadObject (dllpath);
	return steamapi.library != NULL;
}

static cvar_t steam_suppresswarning = {"steam_suppresswarning", "0", CVAR_ARCHIVE};

static void Steam_ShowNotRunningMessage (void)
{
	static const SDL_MessageBoxButtonData buttons[] = {
		{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Continue"},
		{0, 1, "Don't show again"},
	};
	SDL_MessageBoxData messagebox;
	int				   choice = -1;

	if (steam_suppresswarning.value)
		return;

	memset (&messagebox, 0, sizeof (messagebox));
	messagebox.flags = SDL_MESSAGEBOX_INFORMATION;
	messagebox.title = "Steam not running";
	messagebox.message = "Steam must be running in order to unlock Quake achievements,\n"
						 "track total time played, and show in-game status to your friends.\n"
						 "\n"
						 "If this is important to you, start Steam before continuing.\n"
						 "(Start the game with -nosteam to skip Steam entirely.)\n";
	messagebox.buttons = buttons;
	messagebox.numbuttons = countof (buttons);
	if (SDL_ShowMessageBox (&messagebox, &choice) < 0)
	{
		Sys_Printf ("Couldn't show Steam notification: %s\n", SDL_GetError ());
		return;
	}

	if (choice == 1)
	{
		Cvar_SetValueQuick (&steam_suppresswarning, 1);
		// quake.rc loads the config later; keep the user's new preference
		Cbuf_AddText ("steam_suppresswarning 1\n");
	}
}

static qboolean Steam_SetEnv (const char *name, const char *value)
{
#ifdef _WIN32
	return _putenv_s (name, value) == 0;
#else
	return setenv (name, value, 1) == 0;
#endif
}

qboolean Steam_Init (const steamgame_t *game)
{
	char appid[32];

	if (!game->appid)
		return false;

	// Identify as Quake. SteamGameId is set too, so a launch from a "non-Steam game"
	// shortcut (which sets SteamGameId to the shortcut's id) is still reported as Quake.
	q_snprintf (appid, sizeof (appid), "%d", game->appid);
	if (!Steam_SetEnv ("SteamAppId", appid) || !Steam_SetEnv ("SteamGameId", appid))
	{
		Steam_SetStatusText ("Steam: couldn't set the SteamAppId environment variable");
		return false;
	}

	if (!Steam_LoadLibrary (game))
	{
		Steam_SetStatusText ("Steam: couldn't load steam_api64.dll from the Steam Quake folder (rerelease)");
		return false;
	}
	Sys_Printf ("Loaded Steam API library\n");

	if (!Steam_InitFunctions ())
	{
		Steam_Shutdown ();
		Steam_SetStatusText ("Steam: steam_api64.dll is missing functions");
		return false;
	}

	if (!SteamAPI_IsSteamRunning_Func ())
	{
		Sys_Printf ("Steam not running\n");

		Steam_ShowNotRunningMessage ();

		if (SteamAPI_IsSteamRunning_Func ())
			Sys_Printf ("Steam is now running, continuing\n");
		else
			Sys_Printf ("Steam is still not running\n");
	}

	if (!SteamAPI_Init_Func ())
	{
		Steam_Shutdown ();
		Steam_SetStatusText ("Steam: not connected (is Steam running and signed in to the account that owns Quake?)");
		return false;
	}
	steamapi.needs_shutdown = true;

	steamapi.hsteamuser = SteamAPI_GetHSteamUser_Func ();
	steamapi.hsteampipe = SteamAPI_GetHSteamPipe_Func ();
	steamapi.client = SteamInternal_CreateInterface_Func (STEAMAPI_CLIENT_VERSION);
	if (!steamapi.client)
	{
		Steam_Shutdown ();
		Steam_SetStatusText ("Steam: couldn't create the Steam client interface");
		return false;
	}

	steamapi.friends = SteamAPI_ISteamClient_GetISteamFriends_Func (steamapi.client, steamapi.hsteamuser, steamapi.hsteampipe, STEAMAPI_FRIENDS_VERSION);
	if (!steamapi.friends)
		Sys_Printf ("Couldn't initialize SteamFriends interface (no rich presence)\n");

	steamapi.userstats = SteamAPI_ISteamClient_GetISteamUserStats_Func (steamapi.client, steamapi.hsteamuser, steamapi.hsteampipe, STEAMAPI_USERSTATS_VERSION);
	if (!steamapi.userstats)
	{
		Steam_Shutdown ();
		Steam_SetStatusText ("Steam: couldn't initialize the SteamUserStats interface");
		return false;
	}

	Steam_SetStatusText ("Steam: connected as Quake (app 2310): achievements and play time are reported");

	Steam_ClearStatus ();

	return true;
}

void Steam_InitForQuake (void)
{
	steamgame_t steamquake;
	const char *early_read[] = {"steam_suppresswarning"};

	// registered even when Steam is off, so a saved "steam_suppresswarning 1" stays valid
	Cvar_RegisterVariable (&steam_suppresswarning);
	if (CFG_OpenConfig ("config.cfg") == 0)
	{
		CFG_ReadCvars (early_read, countof (early_read));
		CFG_CloseConfig ();
	}
	CFG_ReadCvarOverrides (early_read, countof (early_read));

	if (COM_CheckParm ("-nosteam") || COM_CheckParm ("-nosteamapi"))
	{
		Steam_SetStatusText ("Steam: off (-nosteam on the command line)");
		return;
	}

	if (!Steam_FindGame (&steamquake, QUAKE_STEAM_APPID))
	{
		Steam_SetStatusText ("Steam: the Steam version of Quake is not installed, achievements off");
		return;
	}

	Steam_Init (&steamquake);
}

void Steam_Shutdown (void)
{
	if (!steamapi.library)
		return;
	if (steamapi.needs_shutdown)
		SteamAPI_Shutdown_Func ();
	Steam_ClearFunctions ();
	SDL_UnloadObject (steamapi.library);
	memset (&steamapi, 0, sizeof (steamapi));
	Sys_Printf ("Unloaded Steam API\n");
}

qboolean Steam_IsActive (void)
{
	return steamapi.userstats != NULL;
}

const char *Steam_StatusText (void)
{
	return steam_status;
}

qboolean Steam_SetAchievement (const char *name)
{
	if (!steamapi.userstats || !SteamAPI_ISteamUserStats_SetAchievement_Func (steamapi.userstats, name))
		return false;
	SteamAPI_ISteamUserStats_StoreStats_Func (steamapi.userstats);
	return true;
}

void Steam_ClearStatus (void)
{
	if (steamapi.friends)
		SteamAPI_ISteamFriends_ClearRichPresence_Func (steamapi.friends);
}

void Steam_SetStatus_Menu (void)
{
	if (steamapi.friends)
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "steam_display", "#mainmenu");
}

void Steam_SetStatus_SinglePlayer (const char *map)
{
	if (steamapi.friends)
	{
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "map", map);
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "steam_display", "#singleplayer");
	}
}

void Steam_SetStatus_Multiplayer (int players, int maxplayers, const char *map)
{
	if (steamapi.friends)
	{
		char value[32];
		q_snprintf (value, sizeof (value), "%d", players);
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "steam_player_group_size", value);
		q_snprintf (value, sizeof (value), "%d", maxplayers);
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "max_group_size", value);
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "map", map);
		SteamAPI_ISteamFriends_SetRichPresence_Func (steamapi.friends, "steam_display", "#multiplayer");
	}
}
