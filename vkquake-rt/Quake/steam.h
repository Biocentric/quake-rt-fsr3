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

// steam.h -- Steam achievements, play time and rich presence.
// Ported from Ironwail / vkQuake 1.35+ to vkQuake-RT (quake-rt-fsr3).

#ifndef QUAKE_STEAM_H
#define QUAKE_STEAM_H

#define QUAKE_STEAM_APPID 2310

typedef struct steamgame_s
{
	int	  appid;
	char *subdir;
	char  library[1024];
} steamgame_t;

qboolean Steam_FindGame (steamgame_t *game, int appid);
qboolean Steam_ResolvePath (char *path, size_t pathsize, const steamgame_t *game);

// Finds the Steam copy of Quake and connects to Steam as that app (no-op with -nosteam).
// Call after COM_InitFilesystem.
void	 Steam_InitForQuake (void);
qboolean Steam_Init (const steamgame_t *game);
void	 Steam_Shutdown (void);
qboolean Steam_IsActive (void);
// One line for the console: whether achievements are reported, or why not.
const char *Steam_StatusText (void);

qboolean Steam_SetAchievement (const char *name);

void Steam_ClearStatus (void);
void Steam_SetStatus_Menu (void);
void Steam_SetStatus_SinglePlayer (const char *map);
void Steam_SetStatus_Multiplayer (int players, int maxplayers, const char *map);

#endif // QUAKE_STEAM_H
