// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "design.h"
#include "panels.h"
#include "window.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDataStream>
#include <QDialog>
#include <QFile>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>
#include <zlib.h>

namespace view
{
namespace
{
const QString    positive = "海岸日落，红衣旅人站在礁石上。金色的云层映在海面，白色海鸟掠过远方的群山。\n"
                            "sunset over the ocean, orange sky, teal waves, soft brushwork, "
                            "(warm reflections:1.15), <lora:coast:0.6>";
const QString    negative = "噪点，文字，水印\noversaturated, compression artifacts";
const QString    info     = positive + "\nNegative prompt: " + negative
                          + "\nSteps: 30, Sampler: DPM++ 2M, Schedule type: Karras, CFG scale: 6.5, Seed: 3762810498, "
                            "Size: 1344x768, Model: Coastal Light XL, Denoising strength: 0.42, "
                            "Comment: \"soft, \\\"blue\\\" morning\"";
const QByteArray graph    = R"({
 "3":{"class_type":"KSampler","inputs":{"seed":18446744073709551614,"steps":28,"cfg":7.5,
      "sampler_name":"euler","scheduler":"normal","positive":["12",0],"negative":["12",1],
      "model":["9",0],"latent_image":["5",0],"denoise":1}},
 "4":{"class_type":"CheckpointLoaderSimple","inputs":{"ckpt_name":"coastal-light.safetensors"}},
 "5":{"class_type":"EmptyLatentImage","inputs":{"width":1024,"height":768}},
 "6":{"class_type":"CLIPTextEncode","inputs":{"text":"玻璃海面，远处的灯光\nsoft reflections"}},
 "7":{"class_type":"CLIPTextEncode","inputs":{"text":"noisy, low resolution"}},
 "9":{"class_type":"LoraLoader","inputs":{"lora_name":"sky.safetensors","model":["4",0]}},
 "12":{"class_type":"ControlNetApplyAdvanced","inputs":{"positive":["6",0],"negative":["7",0]}},
 "25":{"class_type":"CLIPTextEncode","inputs":{"text":"unconnected node"}},
 "31":{"class_type":"KSamplerAdvanced","inputs":{"noise_seed":44,"steps":8,
       "positive":["41",0],"negative":["42",0]}},
 "41":{"class_type":"CLIPTextEncodeSDXL","inputs":{"text_g":"second pass","text_l":"local light"}},
 "42":{"class_type":"ConditioningZeroOut","inputs":{"conditioning":["6",0]}}
})";
const QByteArray workflow = R"({
 "nodes":[
   {"id":3,"type":"KSampler","inputs":[{"name":"positive","link":20},{"name":"negative","link":21}],
    "widgets_values":[18446744073709551615,"randomize",24,6,"euler","karras",1]},
   {"id":21,"type":"CLIPTextEncode","widgets_values":["negative branch"]},
   {"id":7,"type":"CLIPTextEncode","widgets_values":["linked positive"]}
 ],
 "links":[[20,7,0,3,1,"CONDITIONING"],[21,21,0,3,2,"CONDITIONING"]]
})";

QByteArray chunk ( const QByteArray& type, const QByteArray& bytes )
{
    QByteArray  data;
    QDataStream stream ( &data, QIODevice::WriteOnly );
    stream << quint32 ( bytes.size () );
    auto crcData = type + bytes;
    stream.writeRawData ( crcData.constData (), int ( crcData.size () ) );
    stream << quint32 (
        crc32 ( 0, reinterpret_cast<const Bytef*> ( crcData.constData () ), uInt ( crcData.size () ) )
    );
    return data;
}

QByteArray textChunk ( QByteArray key, QByteArray value, QByteArray type = "iTXt", bool compressed = false )
{
    QByteArray payload = key + '\0';
    if ( type == "iTXt" )
    {
        payload.append ( char ( compressed ) ).append ( '\0' );
        payload.append ( "zh-CN" ).append ( '\0' ).append ( "说明" ).append ( '\0' );
    }
    else if ( type == "zTXt" )
    {
        compressed = true;
        payload.append ( '\0' );
    }
    return chunk ( type, payload + ( compressed ? qCompress ( value ).mid ( 4 ) : value ) );
}
QByteArray picture ( const char* type = "png" )
{
    QImage image ( 360, 230, QImage::Format_RGB32 );
    image.fill ( QColor ( "#47879f" ) );
    QByteArray result;
    QBuffer    io ( &result );
    io.open ( QIODevice::WriteOnly );
    image.save ( &io, type );
    return result;
}
QByteArray tiffComment ( QString text )
{
    QByteArray  output;
    QDataStream out ( &output, QIODevice::WriteOnly );
    out << quint16 ( 0x4d4d ) << quint16 ( 42 ) << quint32 ( 8 );
    out << quint16 ( 1 ) << quint16 ( 0x8769 ) << quint16 ( 4 ) << quint32 ( 1 ) << quint32 ( 26 ) << quint32 ( 0 );
    out << quint16 ( 1 ) << quint16 ( 0x9286 ) << quint16 ( 7 ) << quint32 ( 8 + text.size () * 2 ) << quint32 ( 44 )
        << quint32 ( 0 );
    out.writeRawData ( "UNICODE\0", 8 );
    for ( auto c : text )
        out << quint16 ( c.unicode () );
    return output;
}
PromptData parseData ( QByteArray bytes )
{
    QBuffer io ( &bytes );
    io.open ( QIODevice::ReadOnly );
    io.seek ( 5 );
    auto parsed = readPrompts ( io, QByteArrayView ( bytes ).first ( qMin<qsizetype> ( 512 * 1024, bytes.size () ) ) );
    if ( io.pos () != 5 )
        return {};
    return parsed;
}
QString field ( const PromptStage& stage, const QString& name )
{
    for ( auto& value : stage.fields )
        if ( value.first == name )
            return value.second;
    return {};
}
} // namespace

class PromptTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir temp;
    QString       first, second, third;
    bool          snapshot ( QWidget* widget, const QString& name )
    {
        auto path = qEnvironmentVariable ( "ASTRA_VIEW_SHOTS" );
        return path.isEmpty () || ( QDir ().mkpath ( path ) && widget->grab ().save ( path + "/" + name + ".png" ) );
    }
    void write ( QString path, QByteArray bytes )
    {
        QFile f ( path );
        QVERIFY ( f.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( f.write ( bytes ), bytes.size () );
    }
private slots:
    void initTestCase ()
    {
        QVERIFY ( temp.isValid () );
        qApp->setApplicationDisplayName ( "AstraView" );
        auto iconPath = qEnvironmentVariable ( "ASTRA_VIEW_ICON" );
        if ( !iconPath.isEmpty () )
            qApp->setWindowIcon ( QIcon ( iconPath ) );
        styleApp ();
        QByteArray base   = picture ();
        auto       sample = qEnvironmentVariable ( "ASTRA_VIEW_FIXTURE" );
        if ( !sample.isEmpty () )
        {
            QFile file ( sample );
            QVERIFY ( file.open ( QIODevice::ReadOnly ) );
            base = file.readAll ();
            QVERIFY ( base.startsWith ( "\x89PNG" ) );
        }
        first  = temp.filePath ( "01 · 潮汐来信.png" );
        second = temp.filePath ( "02 · 海面倒影.png" );
        third  = temp.filePath ( "03 · 普通图片.png" );
        write ( first, QByteArray ( base ).insert ( 33, textChunk ( "parameters", info.toUtf8 (), "iTXt", true ) ) );
        write ( second, QByteArray ( base ).insert ( 33, textChunk ( "prompt", graph, "iTXt", false ) ) );
        write ( third, base );
    }
    void png ()
    {
        Entry e;
        e.path     = first;
        auto image = readPhoto ( e );
        QVERIFY2 ( !image.image.isNull (), qPrintable ( image.error ) );
        auto result = image.prompts;
        QCOMPARE ( result.stages.size (), 1 );
        QCOMPARE ( result.raw, info );
        const auto& stage = result.stages.first ();
        QCOMPARE ( stage.positive, positive );
        QCOMPARE ( stage.negative, negative );
        QCOMPARE ( field ( stage, "Seed" ), "3762810498" );
        QCOMPARE ( field ( stage, "Comment" ), "soft, \"blue\" morning" );
        QCOMPARE ( stage.asText (), info );
        QVERIFY ( readPhoto ( e, true, 72 ).prompts.empty () );
        Entry original;
        original.path = third;
        auto plain    = readPhoto ( original );
        QCOMPARE ( image.image.size (), plain.image.size () );
        QCOMPARE ( image.image.pixelColor ( 0, 0 ), plain.image.pixelColor ( 0, 0 ) );
        QVERIFY ( plain.prompts.empty () );

        auto       bytes     = picture ();
        const auto plainText = QByteArray ( "caf\xe9\r\nNegative prompt: haze\r\nSteps: 16, Seed: 42" );
        for ( auto type : { "tEXt", "zTXt" } )
        {
            auto block = textChunk ( "parameters", plainText, type );
            auto after = QByteArray ( bytes ).insert ( bytes.size () - 12, block );
            auto p     = parseData ( after );
            QCOMPARE ( p.stages.size (), 1 );
            QCOMPARE ( p.stages.first ().positive, "café" );
            QCOMPARE ( p.stages.first ().negative, "haze" );
        }
        auto padded = QByteArray ( bytes ).insert ( 33, chunk ( "tESt", QByteArray ( 530 * 1024, '!' ) ) );
        padded.insert ( padded.size () - 12, textChunk ( "parameters", info.toUtf8 () ) );
        QCOMPARE ( parseData ( padded ).raw, info );
    }
    void comicArchive ()
    {
        if ( codecPath ().isEmpty () )
            QSKIP ( "7-Zip not installed" );
        auto     path = temp.filePath ( "生成图集.cbz" );
        QProcess writer;
        writer.setWorkingDirectory ( temp.path () );
        writer.start ( codecPath (), { "a", "-tzip", "-bd", "-sccUTF-8", path, QFileInfo ( first ).fileName () } );
        QVERIFY ( writer.waitForFinished ( 10000 ) );
        QCOMPARE ( writer.exitCode (), 0 );
        auto gallery = scan ( { path } );
        QCOMPARE ( gallery.entries.size (), 1 );
        auto picture = readPhoto ( gallery.entries.first () );
        QVERIFY2 ( !picture.image.isNull (), qPrintable ( picture.error ) );
        QCOMPARE ( picture.prompts.raw, info );
        QVERIFY ( !QFile::exists ( temp.filePath ( "生成图集/01 · 潮汐来信.png" ) ) );
    }
    void exifComments ()
    {
        auto exif = tiffComment ( info );
        auto jpeg = mergeExif ( picture ( "jpg" ), exif, QSize ( 360, 230 ) );
        QCOMPARE ( parseData ( jpeg ).raw, info );
        auto path = temp.filePath ( "照片.jpg" );
        write ( path, jpeg );
        Entry file;
        file.path    = path;
        auto decoded = readPhoto ( file );
        QVERIFY ( !decoded.image.isNull () );
        QCOMPARE ( decoded.prompts.raw, info );
        QByteArray webp = "RIFF";
        webp += QByteArray ( 4, 0 ) + "WEBP";
        auto riff = [ & ] ( QByteArray type, QByteArray body )
        {
            auto       size = quint32 ( body.size () );
            QByteArray count ( 4, 0 );
            qToLittleEndian ( size, count.data () );
            webp += type + count + body;
            if ( size % 2 )
                webp.append ( '\0' );
        };
        riff ( "VP8 ", QByteArray ( 513 * 1024, 'a' ) );
        riff ( "EXIF", QByteArray ( "Exif\0\0", 6 ) + exif );
        qToLittleEndian<quint32> ( webp.size () - 8, webp.data () + 4 );
        QCOMPARE ( parseData ( webp ).raw, info );
        auto comment = mergeExif ( picture ( "jpg" ), tiffComment ( "ordinary comment" ), QSize ( 360, 230 ) );
        QVERIFY ( parseData ( comment ).empty () );
    }
    void graphs ()
    {
        Entry file;
        file.path   = second;
        auto png    = readPhoto ( file );
        auto prompt = png.prompts;
        QCOMPARE ( prompt.stages.size (), 2 );
        const auto& s = prompt.stages.first ();
        QCOMPARE ( s.positive, "玻璃海面，远处的灯光\nsoft reflections" );
        QCOMPARE ( s.negative, "noisy, low resolution" );
        QCOMPARE ( field ( s, "Seed" ), "18446744073709551614" );
        QCOMPARE ( field ( s, "Model" ), "coastal-light.safetensors" );
        QCOMPARE ( field ( s, "LoRA" ), "sky.safetensors" );
        QCOMPARE ( field ( s, "Size" ), "1024 × 768" );
        QCOMPARE ( prompt.stages.last ().positive, "second pass\nlocal light" );
        QVERIFY ( prompt.stages.last ().negative.isEmpty () );
        auto visual = parseData ( picture ().insert ( 33, textChunk ( "workflow", workflow, "zTXt" ) ) );
        QCOMPARE ( visual.stages.size (), 1 );
        QCOMPARE ( visual.stages.first ().positive, "linked positive" );
        QCOMPARE ( visual.stages.first ().negative, "negative branch" );
        QCOMPARE ( field ( visual.stages.first (), "Seed" ), "18446744073709551615" );
        QCOMPARE ( field ( visual.stages.first (), "Steps" ), "24" );

        auto standalone =
            comfyPrompts ( R"({"1":{"class_type":"CLIPTextEncode","inputs":{"text":"only text"}}})", false );
        QVERIFY ( !standalone.empty () );
        QVERIFY ( standalone.stages.first ().undirected );
        const auto flux = comfyPrompts (
            R"({
          "5":{"class_type":"SamplerCustomAdvanced","inputs":{"guider":["6",0],"noise":["7",0],"sigmas":["9",0]}},
          "6":{"class_type":"BasicGuider","inputs":{"conditioning":["8",0]}},
          "7":{"class_type":"RandomNoise","inputs":{"noise_seed":77}},
          "8":{"class_type":"CLIPTextEncodeFlux","inputs":{"clip_l":"sky","t5xxl":"clear horizon"}},
          "9":{"class_type":"BasicScheduler","inputs":{"steps":19,"scheduler":"simple"}}
        })",
            false
        );
        QCOMPARE ( flux.stages.size (), 1 );
        QCOMPARE ( flux.stages.first ().positive, "sky\nclear horizon" );
        QCOMPARE ( field ( flux.stages.first (), "Seed" ), "77" );
        QCOMPARE ( field ( flux.stages.first (), "Steps" ), "19" );
    }
    void novelAi ()
    {
        auto data = picture ().insert (
            33,
            textChunk ( "Software", "NovelAI", "tEXt" )
                + textChunk ( "Comment", R"({"prompt":"ocean","uc":"rain","seed":91,"scale":5})", "zTXt" )
        );
        auto prompt = parseData ( data );
        QCOMPARE ( prompt.source, "NovelAI" );
        QCOMPARE ( prompt.stages.first ().positive, "ocean" );
        QCOMPARE ( prompt.stages.first ().negative, "rain" );
    }
    void damaged ()
    {
        auto bytes = picture ();
        auto bad   = textChunk ( "parameters", info.toUtf8 () );
        bad[ bad.size () - 1 ] ^= 1;
        QVERIFY ( parseData ( QByteArray ( bytes ).insert ( 33, bad ) ).empty () );
        QVERIFY ( parseData ( QByteArray ( bytes ).insert ( 33, textChunk ( "workflow", "not JSON" ) ) ).empty () );
        QVERIFY ( parseData (
            QByteArray ( bytes ).insert ( 33, textChunk ( "parameters", QByteArray ( 3 * 1024 * 1024, 'x' ), "zTXt" ) )
        )
                .empty () );
        QVERIFY (
            parseData ( QByteArray ( bytes ).insert ( 33, textChunk ( "Description", info.toUtf8 () ) ) ).empty ()
        );
        auto cycle = comfyPrompts (
            R"({
            "1":{"class_type":"KSampler","inputs":{"positive":["2",0]}},
            "2":{"class_type":"ConditioningCombine","inputs":{"conditioning_1":["2",0]}}
        })",
            false
        );
        QVERIFY ( cycle.empty () );
    }
    void panel ()
    {
        Window window ( temp.filePath ( "settings.ini" ) );
        window.resize ( 930, 720 );
        window.show ();
        window.activateWindow ();
        window.open ( { first } );
        QTRY_VERIFY ( window.loaded () );
        QTRY_VERIFY ( window.isActiveWindow () );
        auto surface = window.surface ();
        surface->setFocus ();
        auto action = window.findChild<QAction*> ( "prompts" );
        QVERIFY ( action && action->isEnabled () );
        for ( auto id : { "filePopup", "contextMenu", "pictureMenu" } )
        {
            auto menu = window.findChild<QMenu*> ( id );
            QVERIFY2 ( menu && menu->actions ().contains ( action ), id );
        }
        QTest::keyClick ( surface, Qt::Key_Tab );
        auto button = window.findChild<QPushButton*> ( "exifPrompts" );
        QTRY_VERIFY ( button && button->isVisible () );
        QVERIFY ( snapshot ( &window, "01-info" ) );
        for ( int pass = 0; pass < 4; ++pass )
        {
            QTimer driver;
            bool   reached = false, valid = true;
            connect (
                &driver,
                &QTimer::timeout,
                &driver,
                [ & ]
                {
                    auto dialog = qobject_cast<QDialog*> ( qApp->activeModalWidget () );
                    if ( !dialog )
                        return;
                    driver.stop ();
                    reached       = dialog->objectName () == "promptDialog";
                    auto main     = dialog->findChild<QPlainTextEdit*> ( "promptPositive" );
                    auto avoid    = dialog->findChild<QPlainTextEdit*> ( "promptNegative" );
                    auto grid     = dialog->findChild<QTableWidget*> ( "promptFields" );
                    auto selector = dialog->findChild<QComboBox*> ( "promptStages" );
                    if ( !main || !avoid || !grid || !selector )
                    {
                        valid = false;
                        dialog->reject ();
                        return;
                    }
                    if ( pass == 3 )
                    {
                        valid &= selector->isVisible () && selector->count () == 2;
                        valid &= snapshot ( dialog, "03-comfy" );
                        selector->setCurrentIndex ( 1 );
                        valid &= main->toPlainText () == "second pass\nlocal light" && !avoid->isVisible ();
                    }
                    else
                    {
                        valid &= main->isReadOnly () && main->toPlainText () == positive
                              && avoid->toPlainText () == negative;
                        valid &= !selector->isVisible ();
                        if ( !pass )
                            valid &= snapshot ( dialog, "02-parameters" );
                        // Never use or inspect the user's system clipboard in GUI tests.
                        if ( !pass && qApp->platformName () == "offscreen" )
                        {
                            auto clipboard = qApp->clipboard ();
                            auto cursor    = main->textCursor ();
                            cursor.setPosition ( 0 );
                            cursor.setPosition ( 5, QTextCursor::KeepAnchor );
                            main->setTextCursor ( cursor );
                            main->setFocus ();
                            QTest::keyClick ( main, Qt::Key_C, Qt::ControlModifier );
                            valid &= clipboard->text () == positive.left ( 5 );
                            auto click = [ & ] ( QString id, QString expected )
                            {
                                auto control = dialog->findChild<QAbstractButton*> ( id );
                                if ( !control )
                                {
                                    valid = false;
                                    return;
                                }
                                QTest::mouseClick ( control, Qt::LeftButton );
                                valid &= clipboard->text () == expected;
                            };
                            click ( "copyPositive", positive );
                            click ( "copyNegative", negative );
                            click ( "copyPromptRaw", info );
                            click ( "copyPromptStage", info );
                            grid->setCurrentCell ( 4, 1 );
                            click ( "copyPromptValue", "3762810498" );
                        }
                    }
                    dialog->reject ();
                }
            );
            driver.start ( 180 );
            if ( !pass )
                QTest::mouseClick ( button, Qt::LeftButton );
            else if ( pass == 1 )
                QTest::keyClick ( surface, Qt::Key_P, Qt::AltModifier );
            else if ( pass == 2 )
            {
                QTest::mouseClick ( window.findChild<QToolButton*> ( "exifDetails" ), Qt::LeftButton );
                auto details = window.findChild<QPushButton*> ( "viewPrompts" );
                QVERIFY ( details );
                QTRY_VERIFY ( details->isVisible () );
                QTest::mouseClick ( details, Qt::LeftButton );
            }
            else
            {
                window.open ( { second } );
                QTRY_VERIFY ( window.loaded () && window.fileLabel ().contains ( "海面倒影" ) );
                action->trigger ();
            }
            driver.stop ();
            QVERIFY ( reached );
            QVERIFY ( valid );
            window.activateWindow ();
            surface->setFocus ();
            QTRY_VERIFY ( window.isActiveWindow () );
        }
        window.open ( { third } );
        QTRY_VERIFY ( window.loaded () && window.fileLabel ().contains ( "普通图片" ) );
        QTRY_VERIFY ( !button->isVisible () );
        window.close ();
    }
};
} // namespace view
QTEST_MAIN ( view::PromptTest )
#include "test_prompts.moc"
