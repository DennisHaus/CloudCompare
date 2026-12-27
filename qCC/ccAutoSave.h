#pragma once

// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// Qt
#include <QLockFile>
#include <QObject>
#include <QTimer>

// System
#include <functional>
#include <memory>

class QAction;
class QSettings;

class ccHObject;
class MainWindow;

//! Periodically saves the whole DB tree to a single BIN file (disabled by default)
/** Only one auto-save file exists at any time. It is first written next to its final
    location with a temporary name, and it replaces the previous one only once it is
    complete, so that a crash while saving can't destroy the last valid backup.

    The DB is saved in the GUI thread, so that it can't be modified in the meantime.
**/
class ccAutoSave : public QObject
{
	Q_OBJECT

  public:
	//! Auto-save parameters
	struct Parameters
	{
		//! Whether auto-save is enabled
		bool enabled = false;
		//! Interval between two auto-saves (in minutes)
		int intervalMinutes = 10;
		//! Whether to save in the folder of the last opened or saved file, or in the dedicated folder
		bool useLastFolder = false;
		//! Dedicated folder
		QString folder;
		//! Scenes with more points than this are not saved (in millions of points)
		int maxPointsMillions = 100;

		//! Loads from persistent settings
		void fromPersistentSettings();
		//! Saves to persistent settings
		void toPersistentSettings() const;
	};

	//! Default constructor
	/** \param mainWindow main window
	    \param isBusy function that tells whether an interactive tool is running
	**/
	ccAutoSave(MainWindow* mainWindow, std::function<bool()> isBusy);

	//! Starts the timer if auto-save is enabled, and looks for a file left by a crash
	void start();

	//! Shows the settings dialog
	void showSettingsDialog();

	//! Sets the folder of the last opened or saved file
	void setLastFolder(const QString& folder);

	//! To be called when the user has saved the whole project
	void projectSaved();

	//! To be called when the application is about to quit normally
	void endSession();

	//! Ignores an action when looking for modifications
	void ignoreAction(QAction* action);

	//! Returns the default dedicated folder
	static QString DefaultFolder();

  protected:
	//! Called when the timer expires
	void onTimeout();

	//! Called when any menu or toolbar action is triggered
	void onActionTriggered();

	//! Applies the current parameters
	void applyParameters();

	//! Makes sure that this instance is the only one to auto-save
	bool acquireLock();

	//! Proposes to open the auto-save file if the previous session has crashed
	void checkPreviousSession();

	//! Watches all the menu and toolbar actions
	void watchActions();

	//! Returns whether saving now would be unsafe or would disturb the user
	bool isApplicationBusy() const;

	//! Saves the DB
	bool save(ccHObject* root);

	//! Returns the output folder
	QString outputFolder() const;

  protected:
	//! Main window
	MainWindow* m_mainWindow;
	//! Tells whether an interactive tool is running
	std::function<bool()> m_isBusy;
	//! Parameters
	Parameters m_params;
	//! Timer
	QTimer m_timer;
	//! Lock (only one instance of the application can auto-save)
	std::unique_ptr<QLockFile> m_lock;
	//! Folder of the last opened or saved file
	QString m_lastFolder;
	//! Whether an action was triggered since the last save
	bool m_actionTriggered;
	//! State of the DB when it was last saved
	QByteArray m_savedState;
	//! Whether auto-save is suspended until the application is restarted
	bool m_suspended;
};
