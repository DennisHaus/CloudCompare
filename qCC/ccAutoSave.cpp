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

#include "ccAutoSave.h"

// Local
#include "mainwindow.h"

// Ui
#include <ui_autoSaveSettingsDlg.h>

// CCAppCommon
#include <ccOptions.h>

// CCPluginAPI
#include <ccPersistentSettings.h>

// qCC_db
#include <ccLog.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include <ccScalarField.h>

// qCC_io
#include <BinFilter.h>

// Qt
#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QToolBar>

// System
#include <algorithm>
#include <filesystem>
#include <system_error>

//! Name of the (only) auto-save file
static const char AUTO_SAVE_FILENAME[] = "CloudCompare_autosave.bin";
//! Name of the file being written
static const char TEMP_FILENAME[] = "CloudCompare_autosave.bin.tmp";
//! Delay before trying again when the application is busy (in ms)
static const int BUSY_RETRY_DELAY_MS = 10000;
//! Number of points tested per cloud when looking for modifications
static const unsigned SAMPLES_PER_CLOUD = 1000;

// persistent settings
static const char SETTINGS_GROUP[]      = "AutoSave";
static const char KEY_ENABLED[]         = "enabled";
static const char KEY_INTERVAL[]        = "intervalMinutes";
static const char KEY_USE_LAST_FOLDER[] = "useLastFolder";
static const char KEY_FOLDER[]          = "folder";
static const char KEY_MAX_POINTS[]      = "maxPointsMillions";
static const char KEY_LAST_FILE[]       = "lastFile";
static const char KEY_SESSION_OPEN[]    = "sessionOpen";

//! Returns the total number of points of a (sub)tree
static qint64 CountPoints(const ccHObject* object)
{
	qint64 count = 0;
	if (object->isKindOf(CC_TYPES::POINT_CLOUD))
	{
		count += static_cast<const ccGenericPointCloud*>(object)->size();
	}
	for (unsigned i = 0; i < object->getChildrenNumber(); ++i)
	{
		count += CountPoints(object->getChild(i));
	}
	return count;
}

//! Describes the state of a (sub)tree
/** Large clouds are only sampled: this is meant to detect the modifications
    that are not made through a menu or a toolbar (see ccAutoSave::watchActions).
**/
static void DescribeState(const ccHObject* object, QDataStream& stream)
{
	stream << object->getUniqueID() << object->getName() << object->isEnabled() << object->isVisible();
	stream << object->colorsShown() << object->normalsShown() << object->sfShown() << object->isColorOverridden();
	stream << object->getChildrenNumber() << static_cast<int>(object->metaData().size());

	const float* transformation = object->getGLTransformationHistory().data();
	for (int i = 0; i < 16; ++i)
	{
		stream << transformation[i];
	}

	if (object->isKindOf(CC_TYPES::POLY_LINE))
	{
		const ccPolyline*   polyline = static_cast<const ccPolyline*>(object);
		const ccColor::Rgb& color    = polyline->getColor();
		stream << polyline->size() << polyline->isClosed() << polyline->getWidth() << color.r << color.g << color.b;
	}

	if (object->isA(CC_TYPES::POINT_CLOUD))
	{
		const ccPointCloud* cloud        = static_cast<const ccPointCloud*>(object);
		const unsigned      pointCount   = cloud->size();
		const unsigned      sfCount      = cloud->getNumberOfScalarFields();
		const bool          hasColors    = cloud->hasColors();
		const bool          hasNormals   = cloud->hasNormals();
		const unsigned      samplingStep = std::max(1u, pointCount / SAMPLES_PER_CLOUD);

		stream << pointCount << cloud->getPointSize() << hasColors << hasNormals << sfCount << cloud->getCurrentDisplayedScalarFieldIndex();

		for (unsigned i = 0; i < pointCount; i += samplingStep)
		{
			const CCVector3* P = cloud->getPoint(i);
			stream << P->x << P->y << P->z;
			if (hasColors)
			{
				const ccColor::Rgba& color = cloud->getPointColor(i);
				stream << color.r << color.g << color.b << color.a;
			}
			if (hasNormals)
			{
				stream << static_cast<quint32>(cloud->getPointNormalIndex(i));
			}
		}

		for (unsigned k = 0; k < sfCount; ++k)
		{
			const auto sf = cloud->getScalarField(static_cast<int>(k));
			stream << QString::fromStdString(sf->getName());
			for (unsigned i = 0; i < sf->size(); i += samplingStep)
			{
				stream << static_cast<double>(sf->getValue(i));
			}
		}
	}

	for (unsigned i = 0; i < object->getChildrenNumber(); ++i)
	{
		DescribeState(object->getChild(i), stream);
	}
}

//! Returns a hash of the DB state
static QByteArray ComputeState(const ccHObject* root)
{
	QByteArray  description;
	QDataStream stream(&description, QIODevice::WriteOnly);
	DescribeState(root, stream);

	return QCryptographicHash::hash(description, QCryptographicHash::Sha1);
}

//! Replaces a file by another one (in a single operation)
static bool ReplaceFile(const QString& source, const QString& destination, QString& errorMessage)
{
	// QFile::rename doesn't overwrite existing files
	std::error_code error;
	std::filesystem::rename(QFileInfo(source).filesystemFilePath(), QFileInfo(destination).filesystemFilePath(), error);
	if (error)
	{
		errorMessage = QString::fromLocal8Bit(error.message().c_str());
		return false;
	}
	return true;
}

void ccAutoSave::Parameters::fromPersistentSettings()
{
	QSettings settings;
	settings.beginGroup(SETTINGS_GROUP);
	enabled           = settings.value(KEY_ENABLED, false).toBool();
	intervalMinutes   = std::max(1, settings.value(KEY_INTERVAL, 10).toInt());
	useLastFolder     = settings.value(KEY_USE_LAST_FOLDER, false).toBool();
	folder            = settings.value(KEY_FOLDER, DefaultFolder()).toString();
	maxPointsMillions = std::max(1, settings.value(KEY_MAX_POINTS, 100).toInt());
	settings.endGroup();
}

void ccAutoSave::Parameters::toPersistentSettings() const
{
	QSettings settings;
	settings.beginGroup(SETTINGS_GROUP);
	settings.setValue(KEY_ENABLED, enabled);
	settings.setValue(KEY_INTERVAL, intervalMinutes);
	settings.setValue(KEY_USE_LAST_FOLDER, useLastFolder);
	settings.setValue(KEY_FOLDER, folder);
	settings.setValue(KEY_MAX_POINTS, maxPointsMillions);
	settings.endGroup();
}

ccAutoSave::ccAutoSave(MainWindow* mainWindow, std::function<bool()> isBusy)
    : QObject(mainWindow)
    , m_mainWindow(mainWindow)
    , m_isBusy(std::move(isBusy))
    , m_actionTriggered(false)
    , m_suspended(false)
{
	assert(m_mainWindow);

	m_params.fromPersistentSettings();

	m_timer.setSingleShot(true);
	connect(&m_timer, &QTimer::timeout, this, &ccAutoSave::onTimeout);
}

QString ccAutoSave::DefaultFolder()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("autosave");
}

void ccAutoSave::start()
{
	if (!m_params.enabled)
	{
		return;
	}

	if (acquireLock())
	{
		checkPreviousSession();
	}

	applyParameters();
}

bool ccAutoSave::acquireLock()
{
	if (m_lock)
	{
		return true;
	}

	const QString lockFolder = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
	QDir().mkpath(lockFolder);

	auto lock = std::make_unique<QLockFile>(QDir(lockFolder).filePath("autosave.lock"));
	// the lock only becomes stale if the process that owns it is not running anymore
	lock->setStaleLockTime(0);
	if (!lock->tryLock(0))
	{
		return false;
	}

	m_lock = std::move(lock);
	return true;
}

void ccAutoSave::applyParameters()
{
	m_timer.stop();

	if (!m_params.enabled || m_suspended)
	{
		return;
	}

	if (!acquireLock())
	{
		ccLog::Warning(tr("[Auto-save] Another instance of CloudCompare is already using the auto-save file: auto-save is disabled in this one"));
		return;
	}

	watchActions();

	m_timer.start(m_params.intervalMinutes * 60 * 1000);
	ccLog::Print(tr("[Auto-save] Enabled (every %1 min., folder: %2)").arg(m_params.intervalMinutes).arg(QDir::toNativeSeparators(outputFolder())));
}

void ccAutoSave::checkPreviousSession()
{
	QSettings settings;
	settings.beginGroup(SETTINGS_GROUP);
	const bool    crashed  = settings.value(KEY_SESSION_OPEN, false).toBool();
	const QString filename = settings.value(KEY_LAST_FILE).toString();
	settings.endGroup();

	if (!crashed || filename.isEmpty() || !QFileInfo::exists(filename))
	{
		return;
	}

	const QString date = QLocale().toString(QFileInfo(filename).lastModified(), QLocale::ShortFormat);
	if (QMessageBox::question(m_mainWindow,
	                          tr("Auto-save"),
	                          tr("CloudCompare was not closed properly. An auto-save file is available:\n%1\n(%2)\n\nDo you want to open it?\n\nIt will be overwritten by the next auto-save.").arg(QDir::toNativeSeparators(filename), date),
	                          QMessageBox::Yes | QMessageBox::No,
	                          QMessageBox::Yes)
	    != QMessageBox::Yes)
	{
		// don't ask again
		endSession();
		return;
	}

	const QString  previousFolder        = m_lastFolder;
	const unsigned previousChildrenCount = m_mainWindow->dbRootObject()->getChildrenNumber();
	m_mainWindow->addToDB(QStringList(filename));
	m_lastFolder = previousFolder; // this is not a folder chosen by the user

	if (m_mainWindow->dbRootObject()->getChildrenNumber() == previousChildrenCount)
	{
		// don't overwrite a file that could still be of some use
		m_suspended = true;
		ccLog::Warning(tr("[Auto-save] The auto-save file could not be opened. Auto-save is suspended until the next start, so as not to overwrite it"));
	}
}

void ccAutoSave::watchActions()
{
	// plugins can add actions at any time, so this method is called regularly
	auto watch = [this](const QList<QAction*>& actions)
	{
		for (QAction* action : actions)
		{
			if (!action->property("ccAutoSaveIgnored").toBool())
			{
				connect(action, &QAction::triggered, this, &ccAutoSave::onActionTriggered, Qt::UniqueConnection);
			}
		}
	};

	for (const QMenu* menu : m_mainWindow->findChildren<QMenu*>())
	{
		watch(menu->actions());
	}
	for (const QToolBar* toolbar : m_mainWindow->findChildren<QToolBar*>())
	{
		watch(toolbar->actions());
	}
}

void ccAutoSave::ignoreAction(QAction* action)
{
	action->setProperty("ccAutoSaveIgnored", true);
}

void ccAutoSave::onActionTriggered()
{
	m_actionTriggered = true;
}

void ccAutoSave::setLastFolder(const QString& folder)
{
	m_lastFolder = folder;
}

void ccAutoSave::projectSaved()
{
	if (m_timer.isActive())
	{
		m_actionTriggered = false;
		m_savedState      = ComputeState(m_mainWindow->dbRootObject());
	}
}

void ccAutoSave::endSession()
{
	m_timer.stop();

	if (m_lock)
	{
		QSettings settings;
		settings.beginGroup(SETTINGS_GROUP);
		settings.setValue(KEY_SESSION_OPEN, false);
		settings.endGroup();
	}
}

QString ccAutoSave::outputFolder() const
{
	if (m_params.useLastFolder && !m_lastFolder.isEmpty() && QFileInfo(m_lastFolder).isWritable())
	{
		return m_lastFolder;
	}
	return m_params.folder.isEmpty() ? DefaultFolder() : m_params.folder;
}

bool ccAutoSave::isApplicationBusy() const
{
	if (QApplication::activeModalWidget()
	    || QApplication::activePopupWidget()
	    || QApplication::overrideCursor()
	    || QApplication::mouseButtons() != Qt::NoButton
	    || (m_isBusy && m_isBusy()))
	{
		return true;
	}

	// a computation could be running in another thread
	for (const QWidget* widget : QApplication::topLevelWidgets())
	{
		if (widget->isVisible() && qobject_cast<const QProgressDialog*>(widget))
		{
			return true;
		}
	}

	return false;
}

void ccAutoSave::onTimeout()
{
	if (isApplicationBusy())
	{
		m_timer.start(BUSY_RETRY_DELAY_MS);
		return;
	}

	watchActions();

	ccHObject* root = m_mainWindow->dbRootObject();
	if (root && root->getChildrenNumber() != 0)
	{
		const QByteArray state = ComputeState(root);
		if (m_actionTriggered || state != m_savedState)
		{
			const qint64 pointCount = CountPoints(root);
			if (pointCount > static_cast<qint64>(m_params.maxPointsMillions) * 1000000)
			{
				ccLog::Warning(tr("[Auto-save] Skipped: the scene has too many points (%1 M. / limit: %2 M.)").arg(pointCount / 1.0e6, 0, 'f', 1).arg(m_params.maxPointsMillions));
			}
			else if (save(root))
			{
				m_actionTriggered = false;
				m_savedState      = state;
			}
		}
	}

	m_timer.start(m_params.intervalMinutes * 60 * 1000);
}

bool ccAutoSave::save(ccHObject* root)
{
	const QString folder = outputFolder();
	if (!QDir().mkpath(folder))
	{
		ccLog::Warning(tr("[Auto-save] Can't create folder '%1'").arg(folder));
		return false;
	}

	const QString filename     = QDir(folder).absoluteFilePath(AUTO_SAVE_FILENAME);
	const QString tempFilename = QDir(folder).absoluteFilePath(TEMP_FILENAME);

	m_mainWindow->statusBar()->showMessage(tr("Auto-save in progress..."));
	m_mainWindow->statusBar()->repaint();
	QApplication::setOverrideCursor(Qt::WaitCursor);

	QElapsedTimer timer;
	timer.start();

	QString       errorMessage;
	CC_FILE_ERROR result = CC_FERR_WRITING;
	{
		QFile file(tempFilename);
		if (file.open(QIODevice::WriteOnly))
		{
			try
			{
				// same content as 'File > Save project'
				result = BinFilter::SaveFileV2(file, root->getChildrenNumber() == 1 ? root->getChild(0) : root);
			}
			catch (const std::exception& e)
			{
				result       = CC_FERR_CONSOLE_ERROR;
				errorMessage = e.what();
			}
			file.close();
		}

		// the last bytes are only written when closing the file (the disk could be full)
		if (file.error() != QFileDevice::NoError)
		{
			result       = CC_FERR_WRITING;
			errorMessage = file.errorString();
		}
	}

	const bool success = (result == CC_FERR_NO_ERROR) && ReplaceFile(tempFilename, filename, errorMessage);

	QApplication::restoreOverrideCursor();
	m_mainWindow->statusBar()->clearMessage();

	if (!success)
	{
		QFile::remove(tempFilename);
		ccLog::Warning(tr("[Auto-save] Failed to save '%1' (%2). The previous auto-save file (if any) is unchanged").arg(filename, errorMessage.isEmpty() ? tr("error %1").arg(result) : errorMessage));
		return false;
	}

	// only one auto-save file should remain, even if the folder has changed
	{
		QSettings settings;
		settings.beginGroup(SETTINGS_GROUP);
		const QString previousFilename = settings.value(KEY_LAST_FILE).toString();
		settings.setValue(KEY_LAST_FILE, filename);
		settings.setValue(KEY_SESSION_OPEN, true);
		settings.endGroup();
		settings.sync();

		if (!previousFilename.isEmpty()
		    && QFileInfo(previousFilename).fileName() == AUTO_SAVE_FILENAME
		    && QFileInfo::exists(previousFilename)
		    && QFileInfo(previousFilename).canonicalFilePath() != QFileInfo(filename).canonicalFilePath())
		{
			QFile::remove(previousFilename);
		}
	}

	ccLog::Print(tr("[Auto-save] File '%1' saved (%2 s.)").arg(filename).arg(timer.elapsed() / 1000.0, 0, 'f', 1));
	return true;
}

void ccAutoSave::showSettingsDialog()
{
	QDialog                   dialog(m_mainWindow);
	Ui_AutoSaveSettingsDialog ui;
	ui.setupUi(&dialog);

	ui.enableGroupBox->setChecked(m_params.enabled);
	ui.intervalSpinBox->setValue(m_params.intervalMinutes);
	ui.lastFolderRadioButton->setChecked(m_params.useLastFolder);
	ui.dedicatedFolderRadioButton->setChecked(!m_params.useLastFolder);
	ui.folderLineEdit->setText(QDir::toNativeSeparators(m_params.folder));
	ui.maxPointsSpinBox->setValue(m_params.maxPointsMillions);

	connect(ui.browseToolButton, &QToolButton::clicked, &dialog, [&]()
	        {
		        const QFileDialog::Options options = ccOptions::Instance().useNativeDialogs ? QFileDialog::Options() : QFileDialog::DontUseNativeDialog;
		        const QString              folder  = QFileDialog::getExistingDirectory(&dialog, tr("Auto-save folder"), ui.folderLineEdit->text(), options | QFileDialog::ShowDirsOnly);
		        if (!folder.isEmpty())
		        {
			        ui.folderLineEdit->setText(QDir::toNativeSeparators(folder));
		        } });

	if (!dialog.exec())
	{
		return;
	}

	m_params.enabled           = ui.enableGroupBox->isChecked();
	m_params.intervalMinutes   = ui.intervalSpinBox->value();
	m_params.useLastFolder     = ui.lastFolderRadioButton->isChecked();
	m_params.folder            = QDir::fromNativeSeparators(ui.folderLineEdit->text().trimmed());
	m_params.maxPointsMillions = ui.maxPointsSpinBox->value();
	if (m_params.folder.isEmpty())
	{
		m_params.folder = DefaultFolder();
	}
	m_params.toPersistentSettings();

	applyParameters();
}
