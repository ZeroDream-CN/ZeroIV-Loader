#pragma once

// Disables the automatic handbrake camera swing on follow-vehicle cameras
// (equivalent to FiveM's cam_enableHandbrakeCamera=false) when
// [camera] disableHandbrakeSwing=true in ZeroIV.ini.
namespace camerahooks
{
	void install();
	void tick();
}
