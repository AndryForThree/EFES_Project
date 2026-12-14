#include "App.h"
#include "../BUTTON/button.h"
#include "CAN_Protocol.h"
#include "UI_can.h"
#include "main.h"
#include "music.h"
#include "Banner.h"
#include <stddef.h>

static App_View app_view;

enum {
	APP_SOUND_PRIORITY_UI = 1,
	APP_SOUND_PRIORITY_DRIVE = 2,
	APP_SOUND_PRIORITY_CRITICAL = 4
};

enum {
	APP_FAULT_SENSOR = 1U << 0,
	APP_FAULT_SENSOR_STALE = 1U << 1,
	APP_FAULT_ROAD = 1U << 2,
	APP_FAULT_CAN = 1U << 3,
	APP_FAULT_ACTUATOR = 1U << 4
};

static uint8_t active_faults;

// Temporary demo: raise one example banner every ten seconds
#define APP_BANNER_DEMO		1
#define APP_BANNER_DEMO_MS	10000


// Time after which the road feedback is considered stale
#define APP_CAN_ROAD_DEADLINE_MS	100

// Last road feedback decoded from the CAN bus
static CAN_Protocol_RoadFeedbackData can_road_feedback;
static uint32_t can_road_last_ms;
static bool can_road_seen;


// =======================================================================
// Define all PARAMETERS of the App
// =======================================================================
static const App_Parameter parameter_refresh = {
	.value		= &app_view.UI_refresh_period_ms,
	.minimum	= APP_REFRESH_MIN_MS,
	.maximum	= APP_REFRESH_MAX_MS,
	.step		= APP_REFRESH_STEP_MS,
	.unit		= "ms"
};

static const App_Parameter parameter_developer_mode = {
	.value		= &app_view.developer_mode,
	.minimum	= 0,
	.maximum	= 1,
	.step		= 1,
	.unit		= ""
};

// =======================================================================
// Define the whole MENU of the settings of the App
// =======================================================================
static const App_Menu menu_setting_topLevel;
static const App_Menu menu_display;
static const App_Menu menu_calibration;
static void App_StartSteeringCalibration(void);


static const App_MenuItem settings_items[] = {
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_display
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_calibration
	},
	{
		.label = "Developer Mode",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_developer_mode
	}
};

static const App_MenuItem display_items[] = {
	{
		.label = "Refresh period",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_refresh
	}
};

static const App_MenuItem calibration_items[] = {
	{
		.label = "Steering Wheel",
		.type = APP_ITEM_ACTION,
		.action = App_StartSteeringCalibration
	},
	{
		.label = "Road Side",
		.type = APP_ITEM_ACTION
	}
};

static const App_Menu menu_setting_topLevel = {
	"Settings",
	NULL,
	settings_items,
	sizeof(settings_items) / sizeof(settings_items[0])
};

static const App_Menu menu_display = {
	"Display",
	&menu_setting_topLevel,
	display_items,
	sizeof(display_items) / sizeof(display_items[0])
};

static const App_Menu menu_calibration = {
	"Calibration",
	&menu_setting_topLevel,
	calibration_items,
	sizeof(calibration_items) / sizeof(calibration_items[0])
};


// =======================================================================
// Private handlers
// =======================================================================

// Private handlers prototypes
static void App_MenuBack(void);
static void App_HandleNavigationButton(button_event_t event);
static void App_HandleSettingsButton(button_event_t event);
static void App_HandleCanButton(button_event_t event);
static void App_EditStep(const App_Parameter *parameter, button_id_e button);
static void App_EditRepeatStart(button_id_e button);
static void App_EditRepeatProcess(void);

// Auto-repeat state of a held UP/DOWN while editing a parameter
static struct {
	bool		active;
	button_id_e	button;
	uint32_t	last_ms;
} edit_repeat;


// Apply a BACK to the Menu, move to the higher level menu page!
static void App_MenuBack(void) {
	// Check that a parent menu page is available, and if not, just exit the Menu Navigation!
	if (app_view.menu->parent == NULL) {
		app_view.menu_mode = APP_MENU_CLOSED;
		return;
	}

	const App_Menu* child = app_view.menu;
	app_view.menu = child->parent;	// Move to the parent of current menu page
	
	// Find in the parent menu, the item I was previosuly in, so I can start from there the exploration of the parent menu!
	const App_Menu* parent = app_view.menu;
	for (uint8_t i = 0; i < parent->item_count; i++) {
		if (parent->items[i].type == APP_ITEM_SUBMENU && parent->items[i].submenu == child) {
			app_view.selected_item = i;
			break;
		}
	}
}


static void App_HandleNavigationButton(button_event_t event) {	
	// Long press of OK Button (if not inside settings), returns to home
	if (event.buttonID == BUTTON_OK && event.type == BUTTON_LONG_PRESS) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// Any other long press in Page Navigation is ignored
	if (event.type != BUTTON_SHORT_PRESS) {
		return;
	}

	// In Page Navigation, the horizontal buttons move through the pages
	// and wrap around at both ends
	if (event.buttonID == BUTTON_RIGHT) {
		// BUTTON RIGHT short press --> Show next page
		if (app_view.page == APP_PAGE_COUNT - 1) {
			app_view.page = APP_PAGE_HOME;
		} else {
			app_view.page++;
		}
	} else if (event.buttonID == BUTTON_LEFT) {
		// BUTTON LEFT short press --> Show previous page
		if (app_view.page == APP_PAGE_HOME) {
			app_view.page = APP_PAGE_COUNT - 1;
		} else {
			app_view.page--;
		}
	}
}

static void App_EditStep(const App_Parameter *parameter, button_id_e button) {
	if (button == BUTTON_UP) {
		// Increment the selected parameter by the selected step value
		if (app_view.edit_value <= parameter->maximum - parameter->step) {
			app_view.edit_value += parameter->step;
		}
	} else if (button == BUTTON_DOWN) {
		// Decrement the selected parameter by the selected step value
		if (app_view.edit_value >= parameter->minimum + parameter->step) {
			app_view.edit_value -= parameter->step;
		}
	}
}

// The long press starts the repetition, applying the first step immediately
static void App_EditRepeatStart(button_id_e button) {
	const App_MenuItem *item = &app_view.menu->items[app_view.selected_item];
	edit_repeat.active = true;
	edit_repeat.button = button;
	edit_repeat.last_ms = HAL_GetTick();
	App_EditStep(item->parameter, button);
}

// Called every superloop: repeat the step while the button stays pressed
static void App_EditRepeatProcess(void) {
	if (!edit_repeat.active) {
		return;
	}

	// Leaving the edit mode or releasing the button stops the repetition
	if (app_view.menu_mode != APP_MENU_EDIT) {
		edit_repeat.active = false;
		return;
	}
	if (!button_getState_stable(edit_repeat.button)) {
		edit_repeat.active = false;
		return;
	}

	uint32_t now = HAL_GetTick();
	if (now - edit_repeat.last_ms < APP_EDIT_REPEAT_PERIOD_MS) {
		return;
	}

	const App_MenuItem *item = &app_view.menu->items[app_view.selected_item];
	edit_repeat.last_ms = now;
	App_EditStep(item->parameter, edit_repeat.button);
}

// Enter the selected menu item
static void App_MenuEnter(const App_MenuItem *item) {
	switch (item->type) {
		case APP_ITEM_SUBMENU:
			app_view.menu = item->submenu;	// The menu is now the selected submenu
			app_view.selected_item = 0;		// Start from the first item in this submenu
			break;

		case APP_ITEM_PARAMETER:
			app_view.edit_value = *item->parameter->value;	// Show the current value of the selected parameter to be modified!
			app_view.menu_mode = APP_MENU_EDIT;				// Set the Menu in Edit mode, so it is possible to edit the value of the parameter
			edit_repeat.active = false;						// A previous repetition must not leak into the new edit
			break;

		case APP_ITEM_ACTION:
			if (item->action == NULL) {
				break;
			}
			app_view.confirm_ok = false;					// By default, select the CANCEL option of the action
			app_view.menu_mode = APP_MENU_CONFIRM;			// Enter in the confirmation mode of the menu
			break;
	}
}

static void App_StartSteeringCalibration(void) {
	if (SteeringSensor_calibrationAvailable()) {
		// A left-to-right sweep follows the positive steering direction
		SteeringSensor_startCalibration(true);
	}
	app_view.menu_mode = APP_MENU_STEERING_CALIBRATION;
}

static void App_HandleSettingsButton(button_event_t event) {
	if (app_view.menu_mode == APP_MENU_STEERING_CALIBRATION) {
		if (event.type == BUTTON_SHORT_PRESS) {
			if (event.buttonID == BUTTON_LEFT) {
				SteeringSensor_cancelCalibration();
				app_view.menu_mode = APP_MENU_LIST;
			} else if (event.buttonID == BUTTON_OK && SteeringSensor_calibrationAvailable()) {
				SteeringSensor_confirmCalibration();
			}
		}
		return;
	}

	// On the Settings landing page, OK button (short press) opens the menu, IF the menu was not already open
	// Any other button is used as usual to navigate between pages
	if (app_view.menu_mode == APP_MENU_CLOSED) {
		if ((event.buttonID == BUTTON_OK) && (event.type == BUTTON_SHORT_PRESS)) {
			app_view.menu = &menu_setting_topLevel;	// Select the Top Level menu as the one showed first
			app_view.selected_item = 0;				// Define the index of the item selected in the current menu
			app_view.menu_mode = APP_MENU_LIST;		// The menu, at its startup, must be navigable at its top level
		} else {
			// If the Menu is not open, other buttons are used as usual to navigate between pages
			App_HandleNavigationButton(event);
		}
		return;
	}
	
	// If the Menu Navigation is open, an OK long press returns Home
	const App_Menu*		menu = app_view.menu;
	const App_MenuItem*	item = &menu->items[app_view.selected_item];
	if ((event.buttonID == BUTTON_OK) && (event.type == BUTTON_LONG_PRESS)) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// While editing, holding UP or DOWN starts the automatic repetition
	if (	(app_view.menu_mode == APP_MENU_EDIT)		&&	// Repetition applies to the edit mode only
			(event.type == BUTTON_LONG_PRESS)) {			// The long press starts it
		if ((event.buttonID == BUTTON_UP) || (event.buttonID == BUTTON_DOWN)) {
			App_EditRepeatStart(event.buttonID);
			return;
		}
	}

	// Only short presses of buttons are used to navigate menu!
	if (event.type != BUTTON_SHORT_PRESS) {
		return;
	}

	// Decide how to handle button inputs based on the Menu mode the App is in at the moment
	switch (app_view.menu_mode) {

		case APP_MENU_LIST:
			// Button Down moves the menu selection to next item (at last element it does nothing)
			if ((event.buttonID == BUTTON_DOWN) && (app_view.selected_item + 1 < menu->item_count)) {
				app_view.selected_item++;
			// Button Down moves the menu selection to previous item (at first element it does nothing)
			} else if ((event.buttonID == BUTTON_UP) && (app_view.selected_item != 0)) {
				app_view.selected_item--;
			// OK and RIGHT buttons enter in the selected item, LEFT moves back
			} else if ((event.buttonID == BUTTON_OK) || (event.buttonID == BUTTON_RIGHT)) {
				App_MenuEnter(item);
			} else if (event.buttonID == BUTTON_LEFT) {
				// Move to the previous Menu level!
				App_MenuBack();
			}
			break;

		case APP_MENU_EDIT: {
			// OK and RIGHT confirm the selected parameter value, and save it in App
			if ((event.buttonID == BUTTON_OK) || (event.buttonID == BUTTON_RIGHT)) {
				*item->parameter->value = app_view.edit_value;	// Saves the selected value in the App
				app_view.menu_mode = APP_MENU_LIST;				// Show the previous menu again
			// LEFT discards the edited value
			} else if (event.buttonID == BUTTON_LEFT) {
				app_view.menu_mode = APP_MENU_LIST;
			} else if ((event.buttonID == BUTTON_UP) || (event.buttonID == BUTTON_DOWN)) {
				App_EditStep(item->parameter, event.buttonID);
			}
			break;
		}

		case APP_MENU_CONFIRM:
			if ((event.buttonID == BUTTON_UP) || (event.buttonID == BUTTON_DOWN)) {
				app_view.confirm_ok = !app_view.confirm_ok;
			// Button OK press indicates the confirmation of the selectd action (OK or CANCEL)
			} else if (event.buttonID == BUTTON_OK) {
				if (app_view.confirm_ok) {
					item->action();						// If action is confirmed, launch the function!
				} else {
					app_view.menu_mode = APP_MENU_LIST;	// If the action is cacelled, show the menu again
				}
			// RIGHT always runs the action, LEFT always cancels
			} else if (event.buttonID == BUTTON_RIGHT) {
				item->action();
			} else if (event.buttonID == BUTTON_LEFT) {
				app_view.menu_mode = APP_MENU_LIST;
			}
			break;

		default:
			Error_Handler();
			break;
	}
}




// CAN page keeps the navigation, so only the long OK is handled here
static void App_HandleCanButton(button_event_t event) {
	if (event.buttonID == BUTTON_OK && event.type == BUTTON_LONG_PRESS) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// Left and right always change page, as on every other page
	if (event.buttonID == BUTTON_LEFT || event.buttonID == BUTTON_RIGHT) {
		App_HandleNavigationButton(event);
		return;
	}

	if (event.type == BUTTON_SHORT_PRESS) {
		UI_Can_HandleKey(&app_view, event);
	}
}

// Read the latest road feedback from the CAN bus and keep the App state in sync
static void App_CAN_updateRoadFeedback(void)
{
	CAN_Message message;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_ROAD_FEEDBACK, &message)			&&	// A new frame arrived
			CAN_Protocol_DecodeRoadFeedback(&message.frame, &can_road_feedback)) {	// Frame matches the message
		can_road_last_ms = message.last_ms;
		can_road_seen = true;
	}

	// Until a frame arrives, other producers keep feeding the App state
	if (!can_road_seen) {
		return;
	}

	app_view.road.actual_angle_deci_deg = can_road_feedback.actual_angle_deci_deg;
	app_view.road.received_at_ms = can_road_last_ms;
	app_view.road.valid = true;
	app_view.road.stale = (uint32_t)(HAL_GetTick() - can_road_last_ms) > APP_CAN_ROAD_DEADLINE_MS;
	app_view.operating.vehicle_speed_kmh = can_road_feedback.vehicle_speed_kmh;
	app_view.operating.actuator_ready = can_road_feedback.actuator_ready;
	app_view.operating.can_online = !app_view.road.stale;
}

static void App_ProcessStatus(void)
{
	uint8_t faults = active_faults;
	const Sensor_State *sensor = &app_view.sensor;

	// Only judge a source once a sample has been produced
	if (sensor->received_at_ms != 0) {
		faults &= ~(APP_FAULT_SENSOR | APP_FAULT_SENSOR_STALE);
		if (	!sensor->valid					||	// Sensor sample missing
				!sensor->channel_a_valid		||	// Channel A fault
				!sensor->channel_b_valid		||	// Channel B fault
				sensor->plausibility_fault) {		// Plausibility check failed
			faults |= APP_FAULT_SENSOR;
		}
		if (sensor->stale) {
			faults |= APP_FAULT_SENSOR_STALE;
		}
	}

	if (app_view.road.received_at_ms != 0) {
		faults &= ~APP_FAULT_ROAD;
		if (!app_view.road.valid || app_view.road.stale) {
			faults |= APP_FAULT_ROAD;
		}

		// CAN flags come from the road feedback, so judge them with it
		faults &= ~(APP_FAULT_CAN | APP_FAULT_ACTUATOR);
		if (!app_view.operating.can_online) {
			faults |= APP_FAULT_CAN;
		}
		if (!app_view.operating.actuator_ready) {
			faults |= APP_FAULT_ACTUATOR;
		}
	}

	if ((faults & ~active_faults) != 0U) {
		music_play(MUSIC_SOUND_ERROR, APP_SOUND_PRIORITY_CRITICAL, false, 0);
	}
	active_faults = faults;
}

#if APP_BANNER_DEMO
static const char* const demo_alerts[][2] = {
	{"DEMO BANNER", "Short secondary example"},
	{"SECOND BANNER", "This secondary text is long enough to wrap on two lines inside the box"},
	{"THIRD BANNER", NULL},
	{"LONG PRIMARY TITLE THAT WRAPS BY ITSELF", NULL}
};

static uint32_t demo_next_ms = APP_BANNER_DEMO_MS;
static uint8_t demo_index;

static void App_BannerDemo(void) {
	uint32_t now = HAL_GetTick();
	if ((int32_t)(now - demo_next_ms) < 0) {
		return;
	}
	demo_next_ms = now + APP_BANNER_DEMO_MS;

	const char* primary = demo_alerts[demo_index][0];
	const char* secondary = demo_alerts[demo_index][1];
	demo_index = (demo_index + 1) % (sizeof(demo_alerts) / sizeof(demo_alerts[0]));
	Banner_Show(primary, secondary);
}
#endif

// =======================================================================
// Public API
// =======================================================================

void App_Init(void) {
	// Put all the data in the main App State data structure at 0
	app_view = (App_View){0};
	active_faults = 0;

	// Explicity set all the fields that must not be zero at startup
	app_view.sensor.stale			= true;
	app_view.road.stale				= true;
	app_view.operating.drive_mode	= APP_DRIVE_PARK;
	app_view.page					= APP_PAGE_HOME;
	app_view.menu					= &menu_setting_topLevel;
	app_view.menu_mode				= APP_MENU_CLOSED;
	app_view.UI_refresh_period_ms	= APP_REFRESH_DEFAULT_MS;
	app_view.developer_mode			= APP_DEVELOPER_MODE_DEFAULT;
	app_view.can_selected			= 0;
	app_view.can_open_id			= -1;
	app_view.can_status_open		= false;

	// Initialize all modules directly controlled by the App!
	BUTTON_init();
}

void App_Process(void) {	
	CAN_Process();
	SteeringSensor_process();
	App_ProcessStatus();
	App_CAN_updateRoadFeedback();
	
	// Handle all Button Events
	button_event_t event;
	while (button_getEvent(&event)) {
		// Handle the Mode Button Short Press (always changes the Drive Mode 
		// to the next one)
		if (event.buttonID == BUTTON_MODE) {
			if (event.type == BUTTON_SHORT_PRESS) {
				// PARK can be left only with a long press
				if (app_view.operating.drive_mode != APP_DRIVE_PARK) {
					app_view.operating.drive_mode++;
					if (app_view.operating.drive_mode == APP_DRIVE_COUNT) {
						app_view.operating.drive_mode = APP_DRIVE_NORMAL;
					}
					music_play(MUSIC_SOUND_CONFIRM, APP_SOUND_PRIORITY_UI, false, 0);
				}
			} else {
				// Long press enters and leaves PARK
				if (app_view.operating.drive_mode == APP_DRIVE_PARK) {
					app_view.operating.drive_mode = APP_DRIVE_NORMAL;
				} else {
					app_view.operating.drive_mode = APP_DRIVE_PARK;
				}
				music_play(MUSIC_SOUND_CONFIRM, APP_SOUND_PRIORITY_UI, false, 0);
			}
			continue;
		}

		// The banner owns the commands while it is visible
		if (Banner_IsVisible()) {
			if (event.type == BUTTON_SHORT_PRESS) {
				switch (event.buttonID) {
					case BUTTON_OK:
						Banner_Dismiss();
						break;
					case BUTTON_LEFT:
						Banner_Previous();
						break;
					case BUTTON_RIGHT:
						Banner_Next();
						break;
					default:
						break;
				}
			}
			continue;
		}

		App_Page previous_page = app_view.page;
		App_MenuMode previous_menu_mode = app_view.menu_mode;
		const App_Menu *previous_menu = app_view.menu;
		uint8_t previous_item = app_view.selected_item;
		int32_t previous_value = app_view.edit_value;
		bool previous_confirm = app_view.confirm_ok;

		if (app_view.page == APP_PAGE_SETTINGS) {
			App_HandleSettingsButton(event);
		} else if (app_view.page == APP_PAGE_CAN) {
			App_HandleCanButton(event);
		} else {
			App_HandleNavigationButton(event);
		}

		if (previous_menu_mode == APP_MENU_EDIT && event.buttonID == BUTTON_OK &&
			event.type == BUTTON_SHORT_PRESS) {
			music_play(MUSIC_SOUND_CONFIRM, APP_SOUND_PRIORITY_UI, false, 0);
		} else if (previous_menu_mode == APP_MENU_EDIT && previous_value != app_view.edit_value) {
			music_play(MUSIC_SOUND_SETTING_CHANGE, APP_SOUND_PRIORITY_UI, false, 0);
		} else if (previous_page != app_view.page || previous_menu != app_view.menu ||
			previous_menu_mode != app_view.menu_mode || previous_item != app_view.selected_item ||
			previous_confirm != app_view.confirm_ok) {
			music_play(MUSIC_SOUND_NAVIGATE, APP_SOUND_PRIORITY_UI, false, 0);
		}
	}

	App_EditRepeatProcess();

#if APP_BANNER_DEMO
	App_BannerDemo();
#endif
}

void App_GetView(App_View *view) {
	if (view == NULL) {
		Error_Handler();
		return;
	}
	*view = app_view;
	if (view->menu_mode == APP_MENU_STEERING_CALIBRATION) {
		view->steering_calibration = SteeringSensor_getState();
	}
}
