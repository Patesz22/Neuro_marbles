#pragma once

namespace UI_LoadingScreen
{
	// Loads LoadingScreenEnabled and LoadingScreenImages (HTTPS URLs) from config.txt
	// and starts pre-fetching the first random image in the background.
	void Initialize();

	// Signals the background downloader thread to abort any in-flight HTTPS request.
	void BeginShutdown();

	// Joins the background downloader thread and releases all internal state.
	void Shutdown();

	// Must be called on the Unreal GameThread.
	// Decodes ready HTTPS images, arms map/travel loading screen widgets, and rotates
	// to a new random image after each map transition.
	void Tick();
}
