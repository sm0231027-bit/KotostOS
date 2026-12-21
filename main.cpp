#include <QApplication>
#include <QCloseEvent>
#include <QCollator>
#include <QJniEnvironment>
#include <QJniObject>
#include <QListWidget>
#include <QScroller>
#include <algorithm>

struct AppInfo {
    QString label, package, activity;
    QIcon icon;
};

static QJniObject context()
{
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    return ctx;
}

// Intent(ACTION_MAIN) + CATEGORY_LAUNCHER
static QJniObject launcherIntent()
{
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;)V",
        QJniObject::fromString("android.intent.action.MAIN").object<jstring>());
    intent.callObjectMethod("addCategory", "(Ljava/lang/String;)Landroid/content/Intent;",
        QJniObject::fromString("android.intent.category.LAUNCHER").object<jstring>());
    return intent;
}

// Android Drawable -> QIcon
static QIcon toIcon(const QJniObject &drawable)
{
    if (!drawable.isValid())
        return {};

    constexpr int S = 144;
    QJniObject config = QJniObject::getStaticObjectField(
        "android/graphics/Bitmap$Config", "ARGB_8888", "Landroid/graphics/Bitmap$Config;");
    QJniObject bitmap = QJniObject::callStaticObjectMethod(
        "android/graphics/Bitmap", "createBitmap",
        "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;",
        S, S, config.object());
    QJniObject canvas("android/graphics/Canvas", "(Landroid/graphics/Bitmap;)V",
        bitmap.object());

    drawable.callMethod<void>("setBounds", "(IIII)V", 0, 0, S, S);
    drawable.callMethod<void>("draw", "(Landroid/graphics/Canvas;)V", canvas.object());

    QJniEnvironment env;
    jintArray pixels = env->NewIntArray(S * S);
    bitmap.callMethod<void>("getPixels", "([IIIIIII)V", pixels, 0, S, 0, 0, S, S);

    QImage image(S, S, QImage::Format_ARGB32);
    env->GetIntArrayRegion(pixels, 0, S * S, reinterpret_cast<jint *>(image.bits()));
    env->DeleteLocalRef(pixels);

    return QIcon(QPixmap::fromImage(image));
}

static QList<AppInfo> installedApps()
{
    QList<AppInfo> apps;
    QJniObject pm = context().callObjectMethod(
        "getPackageManager", "()Landroid/content/pm/PackageManager;");
    QJniObject list = pm.callObjectMethod(
        "queryIntentActivities", "(Landroid/content/Intent;I)Ljava/util/List;",
        launcherIntent().object(), 0);

    const int count = list.callMethod<jint>("size");
    for (int i = 0; i < count; ++i) {
        QJniObject info = list.callObjectMethod("get", "(I)Ljava/lang/Object;", i);
        QJniObject activity = info.getObjectField(
            "activityInfo", "Landroid/content/pm/ActivityInfo;");

        AppInfo app;
        app.label = info.callObjectMethod("loadLabel",
            "(Landroid/content/pm/PackageManager;)Ljava/lang/CharSequence;",
            pm.object()).toString();
        app.package = activity.getObjectField("packageName", "Ljava/lang/String;").toString();
        app.activity = activity.getObjectField("name", "Ljava/lang/String;").toString();
        app.icon = toIcon(info.callObjectMethod("loadIcon",
            "(Landroid/content/pm/PackageManager;)Landroid/graphics/drawable/Drawable;",
            pm.object()));
        apps.append(app);
    }

    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(apps.begin(), apps.end(), [&](const AppInfo &a, const AppInfo &b) {
        return collator.compare(a.label, b.label) < 0;
    });
    return apps;
}

static void launch(const QString &package, const QString &activity)
{
    QJniObject intent = launcherIntent();
    intent.callObjectMethod("setClassName",
        "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;",
        QJniObject::fromString(package).object<jstring>(),
        QJniObject::fromString(activity).object<jstring>());
    intent.callObjectMethod("addFlags", "(I)Landroid/content/Intent;",
        0x10000000); // FLAG_ACTIVITY_NEW_TASK
    context().callMethod<void>("startActivity", "(Landroid/content/Intent;)V",
        intent.object());
    QJniEnvironment().checkAndClearExceptions(); // приложение могли удалить
}

class Launcher : public QListWidget {
public:
    Launcher()
    {
        setViewMode(IconMode);
        setMovement(Static);
        setResizeMode(Adjust);
        setWordWrap(true);
        setSelectionMode(NoSelection);
        setVerticalScrollMode(ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setStyleSheet("QListWidget { background:#101418; color:white; border:0; }");
        QScroller::grabGesture(viewport(), QScroller::LeftMouseButtonGesture);

        connect(this, &QListWidget::itemClicked, this, [](QListWidgetItem *item) {
            launch(item->data(Qt::UserRole).toString(),
                   item->data(Qt::UserRole + 1).toString());
        });

        // Обновляем список при возврате (установка/удаление приложений)
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive)
                reload();
        });
        reload();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        updateGrid();
        QListWidget::resizeEvent(event);
    }

    // Кнопка «Назад» не должна закрывать лаунчер
    void closeEvent(QCloseEvent *event) override { event->ignore(); }

private:
    void updateGrid()
    {
        const int cell = viewport()->width() / 4; // 4 колонки
        if (cell <= 0)
            return;
        setIconSize(QSize(cell * 6 / 10, cell * 6 / 10));
        setGridSize(QSize(cell, cell * 13 / 10));
        for (int i = 0; i < count(); ++i)
            item(i)->setSizeHint(gridSize());
    }

    void reload()
    {
        clear();
        for (const AppInfo &app : installedApps()) {
            auto *item = new QListWidgetItem(app.icon, app.label, this);
            item->setData(Qt::UserRole, app.package);
            item->setData(Qt::UserRole + 1, app.activity);
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        }
        updateGrid();
    }
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    Launcher launcher;
    launcher.showMaximized();
    return app.exec();
}
