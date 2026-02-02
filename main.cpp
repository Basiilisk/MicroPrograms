#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>

// -------------------- Config --------------------

struct Config {
    QString rootDir;
    QString resultDir;
    QString lastStem; // prefix for last name (can be empty)
    QString firstStem; // prefix for first name (can be empty)
    QString patrStem; // prefix for patronymic (can be empty)
    QString fromDate;
    QString toDate;
    QString escapeDate;
    QString escapePatr;
    QString showNakazu;

    bool isEscapeDate = false;
    bool isEscapePatr = false;
    bool isShowNakazu = false;
};

static bool loadConfig(const QString& path, Config& cfg)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    while (!ts.atEnd()) {
        const QString line0 = ts.readLine();
        const QString line = line0.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        int eq = line.indexOf('=');
        if (eq < 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key.compare("RootDir", Qt::CaseInsensitive) == 0)
            cfg.rootDir = QDir::fromNativeSeparators(val);
        else if (key.compare("ResultDir", Qt::CaseInsensitive) == 0)
            cfg.resultDir = QDir::fromNativeSeparators(val);
        else if (key.compare("LastName", Qt::CaseInsensitive) == 0)
            cfg.lastStem = val;
        else if (key.compare("FirstName", Qt::CaseInsensitive) == 0)
            cfg.firstStem = val;
        else if (key.compare("PatronymicName", Qt::CaseInsensitive) == 0)
            cfg.patrStem = val;
        else if (key.compare("FromDate", Qt::CaseInsensitive) == 0)
            cfg.fromDate = val;
        else if (key.compare("ToDate", Qt::CaseInsensitive) == 0)
            cfg.toDate = val;
        else if (key.compare("EscapeDate", Qt::CaseInsensitive) == 0)
            cfg.escapeDate = val;
        else if (key.compare("EscapePatronymicName", Qt::CaseInsensitive) == 0)
            cfg.escapePatr = val;
        else if (key.compare("ShowNakazu", Qt::CaseInsensitive) == 0)
            cfg.showNakazu = val;
    }

    if (cfg.escapePatr.compare("yes", Qt::CaseInsensitive) == 0)
        cfg.isEscapePatr = true;
    else if (cfg.escapePatr.compare("no", Qt::CaseInsensitive) == 0)
        cfg.isEscapePatr = false;
    else {
        qDebug() << "!!!Error: Invalid data in EscapePatr, should containe only "
                    "YER or NO, but has:"
                 << cfg.escapePatr;
    }

    if (cfg.showNakazu.compare("yes", Qt::CaseInsensitive) == 0)
        cfg.isShowNakazu = true;
    else if (cfg.showNakazu.compare("no", Qt::CaseInsensitive) == 0)
        cfg.isShowNakazu = false;
    else {
        qDebug() << "!!!Error: Invalid data in showNakazu, should containe only "
                    "YER or NO, but has:"
                 << cfg.showNakazu;
    }

    return !cfg.rootDir.isEmpty() && !cfg.resultDir.isEmpty();
}

// -------------------- Regexes --------------------
// Cyrillic word tokens with apostrophe/hyphen
static QRegularExpression tokenRe(R"((\p{Cyrillic}[\p{Cyrillic}'’\-]+))",
    QRegularExpression::CaseInsensitiveOption);
// Outline lines: "1.", "1.1.", "1 . 1 . 4", "26)" (title optional)
static QRegularExpression outlineRe(
    R"(^(?:\s*)(\d{1,2}(?:\.\d{1,2})*)\.(?:\s*(.*))?$)",
    QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
// Date + order in header (first 500 chars)
static QRegularExpression dateRe(R"(\b(\d{2})\.(\d{2})\.(\d{4})\b)",
    QRegularExpression::CaseInsensitiveOption);
static QRegularExpression ordRe(R"(№\s*(\d+))",
    QRegularExpression::CaseInsensitiveOption);

// -------------------- IO helpers --------------------
static QString readUtf8File(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    return ts.readAll();
}

// -------------------- Core logic --------------------
struct NameOccur {
    int start = 0, end = 0;
    QString fullname;
};
struct OutlineLine {
    int start = 0, end = 0;
    QString line;
};
struct HeaderInfo {
    QString orderNo;
    QString date;
    QDate dt;
};

static QVector<NameOccur> findAllNameOccurrences(
    const QString& text,
    const QString& lastStem,
    const QString& firstStem,
    const QString& patrStem,
    bool isEscapePatr)
{
    const QString Ls = lastStem.toCaseFolded();
    const QString Fs = firstStem.toCaseFolded();
    const QString Ps = patrStem.toCaseFolded();

    // tokenize Cyrillic words
    QVector<QPair<QString, QPair<int, int>>> tokens;
    auto it = tokenRe.globalMatch(text);
    while (it.hasNext()) {
        auto m = it.next();
        tokens.push_back({ m.captured(1),
            { m.capturedStart(), m.capturedEnd() } });
    }

    QVector<NameOccur> out;

    const int step = isEscapePatr ? 2 : 3;
    for (int i = 0; i + step - 1 < tokens.size(); ++i) {

        const QString& w1 = tokens[i].first;
        const QString& w2 = tokens[i + 1].first;

        const bool ok1 = Ls.isEmpty() || w1.toCaseFolded().startsWith(Ls);
        const bool ok2 = Fs.isEmpty() || w2.toCaseFolded().startsWith(Fs);

        if (!ok1 || !ok2)
            continue;

        if (!isEscapePatr) {
            const QString& w3 = tokens[i + 2].first;
            const bool ok3 = Ps.isEmpty() || w3.toCaseFolded().startsWith(Ps);
            if (!ok3)
                continue;

            out.push_back({ tokens[i].second.first,
                tokens[i + 2].second.second,
                w1 + " " + w2 + " " + w3 });
        } else {
            // Patronymic skipped
            out.push_back({ tokens[i].second.first,
                tokens[i + 1].second.second,
                w1 + " " + w2 });
        }
    }

    return out;
}

static QVector<OutlineLine> extractOutlines(const QString& text)
{
    QVector<OutlineLine> res;
    auto it = outlineRe.globalMatch(text);
    while (it.hasNext()) {
        auto m = it.next();
        QString num = m.captured(1);
        // num.replace(QRegularExpression(R"(\s*\.\s*)"), "."); // "1 . 2" -> "1.2"
        //  skip if it looks like a date (dd.mm.yyyy)
        static QRegularExpression dateLike(R"(^\d{1,2}\.\d{1,2}\.\d{4}$)");
        // static QRegularExpression dateLike(R"(^\d{1,2}\.\d{1,2}\.\d{4}$)");
        if (dateLike.match(num).hasMatch()) {
            continue; // ignore this match
        }
        const QString title = m.captured(2).trimmed();
        const QString line = (num.isEmpty() ? title : (num + ". " + title)).trimmed();
        res.push_back({ static_cast<int>(m.capturedStart()),
            static_cast<int>(m.capturedEnd()), line });
    }
    return res;
}

static HeaderInfo extractHeaderInfo(const QString& text,
    int headerChars = 500)
{
    HeaderInfo h;
    const QString head = text.left(headerChars);

    // №
    if (auto m = ordRe.match(head); m.hasMatch())
        h.orderNo = m.captured(1);

    // closest date to first № (if present)
    QList<QPair<int, QString>> cands;
    int ordPos = -1;
    if (!h.orderNo.isEmpty()) {
        auto om = ordRe.match(head);
        if (om.hasMatch())
            ordPos = om.capturedStart();
    }
    auto it = dateRe.globalMatch(head);
    while (it.hasNext()) {
        auto m = it.next();
        const QString d = m.captured(0);
        const int dist = (ordPos >= 0) ? std::abs(m.capturedStart() - ordPos) : cands.size();
        cands.push_back({ dist, d });
    }
    if (!cands.isEmpty()) {
        std::sort(cands.begin(), cands.end(),
            [](auto& a, auto& b) { return a.first < b.first; });
        h.date = cands.first().second;
        h.dt = QDate::fromString(h.date, "dd.MM.yyyy");
    }
    return h;
}

struct FileResult {
    QString fileName;
    HeaderInfo header;
    QVector<QPair<QString, QPair<QString, QString>>>
        records; // fullname, (above, below)
};

static FileResult processFile(const QFileInfo& fi,
    const QString& lastStem,
    const QString& firstStem,
    const QString& patrStem, bool isEscapePatr)
{
    FileResult R;
    R.fileName = fi.fileName();
    const QString text = readUtf8File(fi.absoluteFilePath());

    R.header = extractHeaderInfo(text, 500);
    const auto outlines = extractOutlines(text);
    const auto occs = findAllNameOccurrences(text, lastStem, firstStem, patrStem,
        isEscapePatr);

    for (const auto& occ : occs) {
        QString above, below;
        for (const auto& ol : outlines) {
            if (ol.start < occ.start)
                above = ol.line;
            else if (ol.start > occ.start) {
                below = ol.line;
                break;
            }
        }
        R.records.push_back({ occ.fullname, { above, below } });
    }
    return R;
}

static void writeReport(const QString& outPath,
    const QList<FileResult>& files, bool showNakazu)
{
    QString outText;
    auto printHeader = [&](const QString& label) {
        outText += "__________________________________________________________________\n";
        outText += "_______________________________|" + label + "|________________________________\n";
        outText += "__________________________________________________________________\n";
    };

    int lastYear = -1;
    bool printedOthers = false;

    QString addNakazu = "";

    QString tempText = "";

    for (const auto& fr : files) {
        QString nameWithoutEnd = fr.fileName;
        nameWithoutEnd.replace(".txt", "");
        QString head;
        if (!fr.header.orderNo.isEmpty() || !fr.header.date.isEmpty()) {
            QString nakaz = QString("Наказ командира військової частини А7031 (по стройовій частині) від %2 № %1;")
                                .arg(fr.header.orderNo, fr.header.date);
            head = QString("%1 | %2")
                       .arg(nameWithoutEnd, nakaz);
            if (showNakazu)
                addNakazu += nakaz + "\n";

        } else {
            head = QString("%1 | can't create Наказ командира військової частини А7031 (по стройовій частині)").arg(nameWithoutEnd);
        }

        tempText += head + "\n";

        if (fr.records.isEmpty()) {
            tempText += "  (нема входжень ПІБ за заданими префіксами)\n\n";
            continue;
        }
        for (const auto& rec : fr.records) {
            QString name = "ПІБ: " + rec.first;
            int length = name.length() - 3;
            QString top = "  ┌" + QString(length, QChar(0x2500)) + "┐\n";
            QString middle = "     " + name + "  \n";
            QString bottom = "  └" + QString(length, QChar(0x2500)) + "┘\n";

            tempText += "  ↑ " + rec.second.first + "\n";
            tempText += top + middle + bottom;
            tempText += "  ↓ " + (rec.second.second.isEmpty() ? " END" : rec.second.second) + "\n\n";
        }

        QDate r = fr.header.dt;
        if (r.isValid()) {
            int y = r.year();
            if (y != lastYear) {
                printHeader(QString::number(y));
                lastYear = y;
            }
            outText += tempText;
        } else {
            if (!printedOthers) {
                printHeader("OTHERS");
                printedOthers = true;
            }
            outText += tempText;
        }

        tempText = "";
    }

    if (showNakazu) {
        printHeader("НАКАЗИ");
        outText += addNakazu;
    }

    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "Cannot write:" << outPath;
        return;
    }
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    ts << outText;
    ts.flush();
    f.close();
}

// -------------------- main --------------------
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);

    const QDateTime tsStart = QDateTime::currentDateTime();

    int err = 0;
    int numFiles = 0;
    int allFiles = 0;
    int escapeName = 0;

    qInfo() << "\t_________TimelineExplorer_________";
    qInfo() << "Start parsing: " << tsStart.toString("yyyy-MM-dd hh:mm:ss");

    QString cfgPath = QCoreApplication::applicationDirPath() + "/Paths&Name.txt";

    Config cfg;
    if (!loadConfig(cfgPath, cfg)) {
        qCritical() << "Failed to load config:" << cfgPath
                    << "\nExpected keys: RootDir, ResultDir, LastName, FirstName, "
                       "PatronymicName";
        return 2;
    }

    // Check/create dirs
    if (!QDir(cfg.rootDir).exists()) {
        qCritical() << "RootDir does not exist:" << cfg.rootDir;
        return 3;
    }
    if (!QDir(cfg.resultDir).exists()) {
        if (!QDir().mkpath(cfg.resultDir)) {
            qCritical() << "Cannot create ResultDir:" << cfg.resultDir;
            return 4;
        }
    }
    const QString outDir = cfg.resultDir + "/Output";
    if (!QDir(outDir).exists() && !QDir().mkpath(outDir)) {
        qCritical() << "Cannot create output folder:" << outDir;
        return 5;
    }
    const QString outPath = outDir + "/Result.txt";

    if (cfg.escapeDate.compare("yes", Qt::CaseInsensitive) == 0)
        cfg.isEscapeDate = true;
    else if (cfg.escapeDate.compare("no", Qt::CaseInsensitive) == 0)
        cfg.isEscapeDate = false;
    else {
        qDebug() << "!!!Error: Invalid data in EscapeDate, should containe only "
                    "YER or NO, but has:"
                 << cfg.escapeDate;
        return -1;
    }

    qDebug() << "Parsing start from folder: " << cfg.rootDir;
    qDebug() << "Result lists will store in " << outPath;
    qDebug() << "Search: LastName " << cfg.lastStem << " | FirstName "
             << cfg.firstStem << " | Patronymic " << cfg.patrStem;
    if (cfg.isEscapeDate)
        qDebug() << "Escape searching in dates range from" << cfg.fromDate << "to"
                 << cfg.toDate << "\n";

    // Collect files
    QList<QFileInfo> files;
    QDirIterator it(cfg.rootDir, QStringList() << "*.txt", QDir::Files,
        QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files << QFileInfo(it.next());
        ++allFiles;
    }

    // Process
    QList<FileResult> results;
    results.reserve(files.size());
    for (const auto& fi : std::as_const(files)) {
        auto r = processFile(fi, cfg.lastStem, cfg.firstStem, cfg.patrStem, cfg.isEscapePatr);
        if (!r.records.isEmpty()) {
            results.push_back(std::move(r));
            ++numFiles;
        }
    }

    // Remove from to dates range
    if (cfg.isEscapeDate) {
        QDate from = QDate::fromString(cfg.fromDate, "dd.MM.yyyy");
        QDate to = QDate::fromString(cfg.toDate, "dd.MM.yyyy");

        if (!from.isValid())
            qDebug() << "Invalid data for FromDate:" << cfg.fromDate;
        if (!to.isValid())
            qDebug() << "Invalid data for ToDate:" << cfg.toDate;

        if (from > to) {
            qDebug() << "!!!Error: FromData can't be later than ToDate.\n\t"
                     << cfg.fromDate << " should be earlier than " << cfg.toDate;
            return -1;
        }
        if (from.isValid() && to.isValid()) {
            results.erase(std::remove_if(results.begin(), results.end(),
                              [&](const FileResult& r) {
                                  bool answ = r.header.dt.isValid() && r.header.dt >= from && r.header.dt <= to;
                                  if (answ)
                                      ++escapeName;
                                  return answ;
                              }),
                results.end());
            qDebug() << "Result escaped dates range from " << cfg.fromDate << "to "
                     << cfg.toDate;
        }
    }

    // Sort by header date then filename
    std::sort(results.begin(), results.end(),
        [](const FileResult& a, const FileResult& b) {
            const bool aHas = a.header.dt.isValid();
            const bool bHas = b.header.dt.isValid();
            if (aHas != bHas)
                return aHas && !bHas;
            if (aHas && bHas && a.header.dt != b.header.dt)
                return a.header.dt < b.header.dt;
            return a.fileName < b.fileName;
        });

    writeReport(outPath, results, cfg.isShowNakazu);
    qInfo() << "Results saved to:\t" << outPath;
    qDebug() << "Processed:" << allFiles << "files";
    qDebug() << "Files with found name:" << numFiles;
    if (cfg.isEscapeDate)
        qDebug() << "Escaped file:" << escapeName;

    // ending part
    const QDateTime tsEnd = QDateTime::currentDateTime();
    if (err != 0) {
        qInfo() << "!!!Error: program finished with error" << err
                << tsEnd.toString("yyyy-MM-dd hh:mm:ss");
    }

    qint64 timeMSecRunProg = tsStart.msecsTo(tsEnd);
    quint64 secRun = timeMSecRunProg / 1000;
    quint64 mSecRun = timeMSecRunProg % 1000;
    QString showSec = QString("%1.%2 sec").arg(secRun).arg(mSecRun, 3, 10, QChar('0'));

    qInfo() << "\nProgram successfull finished"
            << tsEnd.toString("yyyy-MM-dd hh:mm:ss")
            << "\nProgram was running:" << showSec;

    return app.exec();
}
