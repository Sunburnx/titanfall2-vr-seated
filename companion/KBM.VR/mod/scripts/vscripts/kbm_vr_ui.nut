global function KbmVR_UIInit
global function KbmVR_ServerLine

struct
{
	array<string> lines
	bool sending = false
} file

void function KbmVR_UIInit()
{
	thread KbmVR_WriteMenuState()
}

// Runs lines on the single-player server. The command needs cheats switched on, and the server only gets to it a
// moment later, so they stay on until it has.
void function KbmVR_ServerLine( string line )
{
	file.lines.append( line )
	if ( file.lines.len() == 1 && !file.sending )
		thread KbmVR_SendLines()
}

void function KbmVR_SendLines()
{
	file.sending = true
	int cheats = GetConVarInt( "sv_cheats" )
	ClientCommand( "sv_cheats 1" )
	wait 0.1
	while ( file.lines.len() > 0 )
	{
		ClientCommand( "script " + file.lines.remove( 0 ) )
		if ( file.lines.len() == 0 )
			wait 0.3
	}
	ClientCommand( "sv_cheats " + cheats )
	file.sending = false
}

// menu open, and the step of the mod's arm span measurement (2 = hold your arms out)
void function KbmVR_WriteMenuState()
{
	string previous = ""
	while ( true )
	{
		string state = ( GetActiveMenu() != null && !uiGlobal.playingVideo ? "1 " : "0 " ) + TF2VR_StartupPhase()
		if ( state != previous )
			NSSaveFile( "ui.txt", state )
		previous = state
		WaitFrame()
	}
}
