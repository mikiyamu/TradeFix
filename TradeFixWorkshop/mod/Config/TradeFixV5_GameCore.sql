-- Makes the game load this mod's DLL as the Gathering Storm core. The DLL loads the game's own
-- core, fixes the trade route search in memory and passes everything else on unchanged.
-- PackageId is the <Mod id> of TradeFix.modinfo. The file is Binaries/Win64/<DllPrefix>_FinalRelease.dll.
-- Does nothing if another mod has already put its own core here.
UPDATE GameCores SET PackageId = 'f703781f-4d9f-48d8-af3a-ab4ccd8f0d50', DllPrefix = 'GameCore_XP2_TradeFix'
WHERE GameCore = 'Expansion2' AND DllPrefix = 'GameCore_XP2';
