#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonParseError>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QDir>
#include <QSaveFile>
#include <QTextStream>
#include <QRegularExpression>
#include <QMimeDatabase>
#include <QMimeType>
#include <QDateTime>
#include <QUuid>
#include <QSet>
#include <QByteArray>

#include <algorithm>
#include <cstdio>

class BraveImageDownloader
{
public:
    explicit BraveImageDownloader(const QString &apiKey)
        : m_apiKey(apiKey),
        m_out(stdout)
    {
    }

    // Search and download images.
    void downloadImages(const QString &keyword, int count)
    {
        m_out << "\nSearching for: "
              << keyword << Qt::endl;

        const QJsonArray results = searchImages(keyword, count);

        if (results.isEmpty()) {
            m_out << "No image results available."
                  << Qt::endl;
            return;
        }

        const QString folder = createFolder(keyword);

        if (folder.isEmpty()) {
            m_out << "Failed to create output directory."
                  << Qt::endl;
            return;
        }

        m_out << "Found " << results.size()
              << " image results." << Qt::endl;

        m_out << "Output directory: "
              << QDir(folder).absolutePath()
              << Qt::endl;

        int downloaded = 0;
        int failed = 0;

        QSet<QString> visitedUrls;

        // Process search results until the requested count is reached.
        for (const QJsonValue &value : results) {

            if (downloaded >= count)
                break;

            const QJsonObject item = value.toObject();

            const QString originalUrl =
                item.value("properties")
                    .toObject()
                    .value("url")
                    .toString();

            const QString thumbnailUrl =
                item.value("thumbnail")
                    .toObject()
                    .value("src")
                    .toString();

            m_out << "\n[" << downloaded + 1
                  << "/" << count
                  << "] Downloading image..."
                  << Qt::endl;

            bool success = false;

            // Try downloading the original image first.
            if (!originalUrl.isEmpty() &&
                !visitedUrls.contains(originalUrl)) {

                visitedUrls.insert(originalUrl);

                success = downloadImage(
                    originalUrl,
                    folder,
                    downloaded + 1
                    );
            }

            // Fall back to the thumbnail if the original fails.
            if (!success &&
                !thumbnailUrl.isEmpty() &&
                !visitedUrls.contains(thumbnailUrl)) {

                m_out << "Trying thumbnail..."
                      << Qt::endl;

                visitedUrls.insert(thumbnailUrl);

                success = downloadImage(
                    thumbnailUrl,
                    folder,
                    downloaded + 1
                    );
            }

            if (success) {
                ++downloaded;
            } else {
                ++failed;

                m_out << "Image download failed."
                      << Qt::endl;
            }
        }

        // Print the download summary.
        m_out << "\n================================"
              << Qt::endl;

        m_out << "Download completed." << Qt::endl;
        m_out << "Keyword    : " << keyword << Qt::endl;
        m_out << "Requested  : " << count << Qt::endl;
        m_out << "Downloaded : " << downloaded << Qt::endl;
        m_out << "Failed     : " << failed << Qt::endl;
        m_out << "Directory  : " << folder << Qt::endl;

        m_out << "================================\n"
              << Qt::endl;
    }

private:
    struct HttpResponse
    {
        QByteArray data;
        int statusCode = 0;
        int errorCode = 0;
        bool timedOut = false;

        bool isSuccess() const
        {
            return !timedOut &&
                   errorCode == 0 &&
                   statusCode >= 200 &&
                   statusCode < 300;
        }
    };

    // Execute an HTTP GET request with a timeout.
    HttpResponse httpGet(
        const QNetworkRequest &request,
        int timeoutMs = 30000)
    {
        HttpResponse response;

        QNetworkReply *reply = m_manager.get(request);

        QEventLoop loop;
        QTimer timer;

        timer.setSingleShot(true);

        QObject::connect(
            reply,
            &QNetworkReply::finished,
            &loop,
            &QEventLoop::quit
            );

        QObject::connect(
            &timer,
            &QTimer::timeout,
            &loop,
            [&]() {
                response.timedOut = true;
                reply->abort();
                loop.quit();
            }
            );

        timer.start(timeoutMs);

        if (!reply->isFinished())
            loop.exec();

        timer.stop();

        response.statusCode =
            reply->attribute(
                     QNetworkRequest::HttpStatusCodeAttribute
                     ).toInt();

        response.errorCode =
            static_cast<int>(reply->error());

        if (!response.timedOut)
            response.data = reply->readAll();

        reply->deleteLater();

        return response;
    }

    // Search images using the Brave Image Search API.
    QJsonArray searchImages(
        const QString &keyword,
        int count)
    {
        // Request additional results to compensate for failed downloads.
        const int searchCount = std::min(
            200,
            count + std::max(5, count / 2)
            );

        QByteArray encodedUrl =
            "https://api.search.brave.com"
            "/res/v1/images/search?q=";

        encodedUrl += QUrl::toPercentEncoding(keyword);
        encodedUrl += "&count=";
        encodedUrl += QByteArray::number(searchCount);
        encodedUrl += "&safesearch=off";

        const QUrl url = QUrl::fromEncoded(encodedUrl);

        QNetworkRequest request(url);

        request.setRawHeader(
            "Accept",
            "application/json"
            );

        request.setRawHeader(
            "X-Subscription-Token",
            m_apiKey.toUtf8()
            );

        // Prevent the API key from being forwarded by redirects.
        request.setAttribute(
            QNetworkRequest::RedirectPolicyAttribute,
            QNetworkRequest::ManualRedirectPolicy
            );

        const HttpResponse response = httpGet(request);

        if (!response.isSuccess()) {

            if (response.timedOut) {
                m_out << "API request timed out."
                      << Qt::endl;
            } else {
                m_out << "API request failed. HTTP status: "
                      << response.statusCode
                      << ", network error: "
                      << response.errorCode
                      << Qt::endl;

                if (response.statusCode == 401 ||
                    response.statusCode == 403) {
                    m_out << "Please check your API key "
                             "and subscription."
                          << Qt::endl;
                }

                if (response.statusCode == 429) {
                    m_out << "API rate limit exceeded."
                          << Qt::endl;
                }

                if (!response.data.isEmpty()) {
                    m_out << QString::fromUtf8(response.data)
                    << Qt::endl;
                }
            }

            return {};
        }

        QJsonParseError parseError;

        const QJsonDocument document =
            QJsonDocument::fromJson(
                response.data,
                &parseError
                );

        if (parseError.error != QJsonParseError::NoError ||
            !document.isObject()) {

            m_out << "Invalid API response."
                  << Qt::endl;

            return {};
        }

        return document.object()
            .value("results")
            .toArray();
    }

    // Download and save a single image.
    bool downloadImage(
        const QString &imageUrl,
        const QString &folder,
        int index)
    {
        const QUrl url(imageUrl);

        if (!url.isValid() ||
            url.host().isEmpty() ||
            (url.scheme() != "http" &&
             url.scheme() != "https")) {

            m_out << "Invalid image URL."
                  << Qt::endl;

            return false;
        }

        QNetworkRequest request(url);

        request.setRawHeader(
            "User-Agent",
            "Mozilla/5.0"
            );

        request.setRawHeader(
            "Accept",
            "image/*"
            );

        // Follow safe HTTP redirects.
        request.setAttribute(
            QNetworkRequest::RedirectPolicyAttribute,
            QNetworkRequest::NoLessSafeRedirectPolicy
            );

        const HttpResponse response = httpGet(request);

        if (!response.isSuccess()) {

            if (response.timedOut) {
                m_out << "Image request timed out."
                      << Qt::endl;
            } else {
                m_out << "Image request failed. HTTP status: "
                      << response.statusCode
                      << Qt::endl;
            }

            return false;
        }

        if (response.data.isEmpty()) {
            m_out << "Empty image response."
                  << Qt::endl;
            return false;
        }

        // Detect the image format from its binary data.
        QMimeDatabase mimeDatabase;

        const QMimeType mimeType =
            mimeDatabase.mimeTypeForData(response.data);

        if (!mimeType.name().startsWith("image/")) {
            m_out << "Response is not a valid image type."
                  << Qt::endl;
            return false;
        }

        QString extension = mimeType.preferredSuffix();

        if (extension.isEmpty())
            extension = "img";

        if (extension == "jpeg")
            extension = "jpg";

        // Generate a sequential file name.
        const QString fileName =
            QString("%1.%2")
                .arg(index, 4, 10, QChar('0'))
                .arg(extension);

        const QString filePath =
            QDir(folder).filePath(fileName);

        // Use atomic file saving to avoid incomplete files.
        QSaveFile file(filePath);

        if (!file.open(QIODevice::WriteOnly)) {
            m_out << "Failed to open output file."
                  << Qt::endl;
            return false;
        }

        if (file.write(response.data) != response.data.size()) {
            file.cancelWriting();

            m_out << "Failed to write image data."
                  << Qt::endl;
            return false;
        }

        if (!file.commit()) {
            m_out << "Failed to save image file."
                  << Qt::endl;
            return false;
        }

        m_out << "Saved: " << fileName
              << " ("
              << QString::number(
                     response.data.size() / 1024.0,
                     'f',
                     1
                     )
              << " KB)"
              << Qt::endl;

        return true;
    }

    // Create a unique output directory for each search.
    QString createFolder(const QString &keyword)
    {
        QString safeName = keyword.trimmed();

        // Replace characters that are invalid in file names.
        safeName.replace(
            QRegularExpression(
                R"([<>:"/\\|?*\x00-\x1F])"
                ),
            "_"
            );

        safeName.replace(
            QRegularExpression("\\s+"),
            "_"
            );

        safeName = safeName.left(80);

        if (safeName.isEmpty())
            safeName = "images";

        const QString timestamp =
            QDateTime::currentDateTime()
                .toString("yyyyMMdd_HHmmss");

        const QString uniqueId =
            QUuid::createUuid()
                .toString(QUuid::WithoutBraces)
                .left(8);

        const QString folder =
            QString("downloads/%1_%2_%3")
                .arg(timestamp)
                .arg(safeName)
                .arg(uniqueId);

        if (!QDir().mkpath(folder))
            return {};

        return folder;
    }

private:
    QString m_apiKey;
    QNetworkAccessManager m_manager;
    QTextStream m_out;
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    QTextStream in(stdin);
    QTextStream out(stdout);

    out << "================================"
        << Qt::endl;
    out << "     Brave Image Downloader"
        << Qt::endl;
    out << "================================"
        << Qt::endl;

    // Request the API key only once per session.
    out << "\nEnter Brave API key: " << Qt::flush;

    const QString apiKey = in.readLine().trimmed();

    if (apiKey.isEmpty()) {
        out << "API key cannot be empty."
            << Qt::endl;
        return 1;
    }

    BraveImageDownloader downloader(apiKey);

    out << "API key loaded successfully."
        << Qt::endl;

    // Keep accepting new search requests.
    while (true) {

        out << "\nEnter keyword (or 'exit' to quit): "
            << Qt::flush;

        const QString line = in.readLine();

        if (line.isNull())
            break;

        const QString keyword = line.trimmed();

        if (keyword.compare(
                "exit",
                Qt::CaseInsensitive
                ) == 0) {
            break;
        }

        if (keyword.isEmpty()) {
            out << "Keyword cannot be empty."
                << Qt::endl;
            continue;
        }

        int count = 0;

        // Validate the requested image count.
        while (true) {

            out << "Enter number of images (1-200): "
                << Qt::flush;

            const QString countInput = in.readLine();

            if (countInput.isNull()) {
                out << "\nGoodbye!" << Qt::endl;
                return 0;
            }

            bool ok = false;

            count = countInput.trimmed().toInt(&ok);

            if (ok && count >= 1 && count <= 200)
                break;

            out << "Invalid count. Please enter "
                   "a number between 1 and 200."
                << Qt::endl;
        }

        // Start downloading the requested images.
        downloader.downloadImages(keyword, count);
    }

    out << "\nGoodbye!" << Qt::endl;

    return 0;
}