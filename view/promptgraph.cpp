// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "prompt.h"

#include <algorithm>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace view
{
namespace
{
struct Node
{
    QString     type, title;
    QJsonObject inputs;
};
using Graph = QHash<QString, Node>;

QByteArray exactIntegers ( const QString& json )
{
    // ComfyUI seeds can cover all unsigned 64 bits. JSON numbers beyond Qt's
    // signed integer range would otherwise become rounded doubles. Only touch
    // numeric tokens outside string values, including workflow widget arrays.
    auto       bytes = json.toUtf8 ();
    QByteArray result;
    result.reserve ( bytes.size () );
    qsizetype start = 0;
    for ( qsizetype i = 0; i < bytes.size (); )
    {
        if ( bytes[ i ] == '"' )
        {
            ++i;
            while ( i < bytes.size () )
            {
                const auto c = bytes[ i++ ];
                if ( c == '\\' && i < bytes.size () )
                    ++i;
                else if ( c == '"' )
                    break;
            }
            continue;
        }
        if ( ( bytes[ i ] < '0' || bytes[ i ] > '9' ) && bytes[ i ] != '-' )
        {
            ++i;
            continue;
        }
        auto j       = i++;
        bool integer = bytes[ j ] != '0';
        while ( i < bytes.size () )
        {
            auto c = bytes[ i ];
            if ( c >= '0' && c <= '9' )
            {
                ++i;
                continue;
            }
            if ( c != '.' && c != '-' && c != '+' && c != 'e' && c != 'E' )
                break;
            ++i;
            integer = false;
        }
        if ( !integer || i - j < 16 || i - j > 20 )
            continue;
        result.append ( bytes.constData () + start, j - start );
        result.append ( '"' ).append ( bytes.constData () + j, i - j ).append ( '"' );
        start = i;
    }
    if ( !start )
        return bytes;
    return result.append ( bytes.constData () + start, bytes.size () - start );
}

QString scalar ( const QJsonValue& value )
{
    if ( value.isString () )
        return value.toString ();
    if ( value.isDouble () )
        return value.toVariant ().toString ();
    return {};
}
QString reference ( const QJsonValue& value )
{
    const auto a = value.toArray ();
    return a.size () >= 2 ? scalar ( a.first () ) : QString ();
}
bool textNode ( const Node& n )
{
    return n.type.contains ( "TextEncode", Qt::CaseInsensitive ) || n.type.contains ( "CLIPText", Qt::CaseInsensitive );
}

Graph readGraph ( QJsonObject root, bool workflow )
{
    Graph graph;
    if ( !workflow )
    {
        if ( root.value ( "prompt" ).isObject ()
             && root.value ( "prompt" ).toObject ().value ( "class_type" ).isUndefined () )
            root = root.value ( "prompt" ).toObject ();
        if ( root.size () > 4096 )
            return {};
        for ( auto it = root.constBegin (); it != root.constEnd (); ++it )
        {
            const auto raw  = it.value ().toObject ();
            auto       type = raw.value ( "class_type" ).toString ();
            if ( type.isEmpty () )
                continue;
            graph.insert (
                it.key (),
                { type,
                    raw.value ( "_meta" ).toObject ().value ( "title" ).toString (),
                    raw.value ( "inputs" ).toObject () }
            );
        }
        return graph;
    }

    // In the visual workflow, input sockets refer to link IDs. Rebuild the
    // same edge representation as the executable prompt before resolving text.
    const auto nodes = root.value ( "nodes" ).toArray (), links = root.value ( "links" ).toArray ();
    if ( nodes.size () > 4096 || links.size () > 16384 )
        return {};
    QHash<QString, QJsonArray> sources;
    for ( const auto& link : links )
    {
        const auto array = link.toArray ();
        if ( array.size () >= 3 )
            sources.insert ( scalar ( array[ 0 ] ), { array[ 1 ], array[ 2 ] } );
        else if ( link.isObject () )
        {
            auto object = link.toObject ();
            sources.insert (
                scalar ( object.value ( "id" ) ),
                { object.value ( "origin_id" ), object.value ( "origin_slot" ) }
            );
        }
    }
    for ( const auto& node : nodes )
    {
        const auto object = node.toObject ();
        auto       id     = scalar ( object.value ( "id" ) );
        if ( id.isEmpty () )
            continue;
        Node       n{ object.value ( "type" ).toString (), object.value ( "title" ).toString (), {} };
        const auto sockets = object.value ( "inputs" ).toArray ();
        for ( const auto& socket : sockets )
        {
            auto input = socket.toObject ();
            auto link  = scalar ( input.value ( "link" ) );
            if ( !link.isEmpty () && sources.contains ( link ) )
                n.inputs.insert ( input.value ( "name" ).toString (), sources.value ( link ) );
        }
        const auto widgets = object.value ( "widgets_values" ).toArray ();
        auto       put     = [ & ] ( const QString& key, int index )
        {
            if ( index < widgets.size () && !n.inputs.contains ( key ) )
                n.inputs.insert ( key, widgets.at ( index ) );
        };
        if ( n.type == "KSampler" || n.type == "KSamplerAdvanced" )
        {
            bool      advanced = n.type == "KSamplerAdvanced";
            const int seed     = advanced ? 1 : 0;
            put ( advanced ? "noise_seed" : "seed", seed );
            const int first = seed + 1;
            const int steps = widgets.size () > first && widgets[ first ].isString () ? first + 1 : first;
            put ( "steps", steps );
            put ( "cfg", steps + 1 );
            put ( "sampler_name", steps + 2 );
            put ( "scheduler", steps + 3 );
            if ( !advanced )
                put ( "denoise", steps + 4 );
        }
        else if ( n.type == "CLIPTextEncodeSDXL" )
        {
            put ( "text_g", 6 );
            put ( "text_l", 7 );
        }
        else if ( n.type == "CLIPTextEncodeFlux" )
        {
            put ( "clip_l", 0 );
            put ( "t5xxl", 1 );
        }
        else if ( textNode ( n ) || n.type == "PrimitiveNode" )
            put ( "text", 0 );
        else if ( n.type.startsWith ( "CheckpointLoader" ) )
            put ( "ckpt_name", 0 );
        else if ( n.type == "UNETLoader" )
            put ( "unet_name", 0 );
        else if ( n.type.startsWith ( "Empty" ) && n.type.contains ( "Latent" ) )
        {
            put ( "width", 0 );
            put ( "height", 1 );
        }
        graph.insert ( id, n );
    }
    return graph;
}

struct Resolver
{
    const Graph& graph;
    int          visits = 0;
    QString      value ( QJsonValue input )
    {
        for ( int depth = 0; depth < 16 && input.isArray () && ++visits <= 512; ++depth )
        {
            const auto parameters = graph.value ( reference ( input ) ).inputs;
            input                 = {};
            for ( auto key : { "text", "value", "string", "input", "seed", "noise_seed" } )
                if ( parameters.contains ( key ) )
                {
                    input = parameters.value ( key );
                    break;
                }
        }
        return scalar ( input );
    }

    QString text ( const QJsonValue& source, bool negative )
    {
        QSet<QString> seen;
        QStringList   lines;
        qsizetype     size = 0;
        auto          add  = [ & ] ( const QString& s )
        {
            if ( s.isEmpty () || lines.contains ( s ) || size + s.size () > 256 * 1024 )
                return;
            size += s.size ();
            lines.append ( s );
        };
        auto walk = [ & ] ( auto&& self, const QJsonValue& edge, int depth ) -> void
        {
            if ( depth > 32 || ++visits > 512 )
                return;
            if ( edge.isString () )
            {
                add ( edge.toString () );
                return;
            }
            auto id = reference ( edge );
            if ( id.isEmpty () || seen.contains ( id ) )
                return;
            seen.insert ( id );
            const auto node = graph.value ( id );
            if ( node.type == "ConditioningZeroOut" )
                return;
            const auto& in = node.inputs;
            for ( auto key : { "text", "text_g", "text_l", "clip_l", "t5xxl", "prompt", "string" } )
                if ( in.contains ( key ) )
                    add ( value ( in.value ( key ) ) );
            if ( textNode ( node ) )
                return;
            // Never cross the two branches of ControlNet or a CFG guider.
            const auto side = negative ? "negative" : "positive";
            if ( in.contains ( side ) )
                self ( self, in.value ( side ), depth + 1 );
            for (
                auto key :
                { "conditioning",
                    "conditioning_1",
                    "conditioning_2",
                    "conditioning_to",
                    "conditioning_from",
                    "conditioning1",
                    "conditioning2",
                    "input" }
            )
                if ( in.contains ( key ) )
                    self ( self, in.value ( key ), depth + 1 );
        };
        walk ( walk, source, 0 );
        return lines.join ( "\n" );
    }

    PromptStage stage ( const QString& id )
    {
        auto sampler = graph.value ( id );
        auto in      = sampler.inputs;
        auto linked  = [ & ] ( const QString& key )
        {
            return graph.value ( reference ( in.value ( key ) ) ).inputs;
        };
        const auto  guider    = linked ( "guider" );
        const auto  condition = guider.isEmpty () ? in : guider;
        PromptStage stage;
        stage.title = sampler.type + "  #" + id;
        stage.positive =
            text ( condition.value ( condition.contains ( "positive" ) ? "positive" : "conditioning" ), false );
        stage.negative = text ( condition.value ( "negative" ), true );
        if ( stage.positive.isEmpty () && stage.negative.isEmpty () )
            return {};
        auto add = [ & ] ( const QString& key, const QString& s )
        {
            if ( !s.isEmpty () && s.size () <= 8192 )
                stage.fields.append ( { key, s } );
        };
        auto inherited = [ & ] ( const QString& key, const QJsonObject& other )
        {
            return value ( in.contains ( key ) ? in.value ( key ) : other.value ( key ) );
        };
        const auto schedule = linked ( "sigmas" ), noise = linked ( "noise" ), sample = linked ( "sampler" );
        add ( "Steps", inherited ( "steps", schedule ) );
        add ( "Sampler", inherited ( "sampler_name", sample ) );
        add ( "Scheduler", inherited ( "scheduler", schedule ) );
        add ( "CFG scale", inherited ( "cfg", guider ) );
        add ( "Seed", in.contains ( "seed" ) ? value ( in.value ( "seed" ) ) : inherited ( "noise_seed", noise ) );
        add ( "Denoising strength", inherited ( "denoise", schedule ) );
        auto latent = linked ( "latent_image" );
        auto width = value ( latent.value ( "width" ) ), height = value ( latent.value ( "height" ) );
        if ( !width.isEmpty () && !height.isEmpty () )
            add ( "Size", width + " × " + height );
        auto          model = in.contains ( "model" ) ? in.value ( "model" ) : guider.value ( "model" );
        QSet<QString> seen;
        for ( int depth = 0; depth < 16; ++depth )
        {
            auto loader = reference ( model );
            if ( loader.isEmpty () || seen.contains ( loader ) )
                break;
            seen.insert ( loader );
            const auto data = graph.value ( loader ).inputs;
            add ( "LoRA", value ( data.value ( "lora_name" ) ) );
            add ( "Model", value ( data.value ( "ckpt_name" ) ) );
            add ( "Model", value ( data.value ( "unet_name" ) ) );
            model = data.value ( "model" );
        }
        return stage;
    }
};
} // namespace

PromptData comfyPrompts ( const QString& json, bool workflow )
{
    const auto graph = readGraph ( QJsonDocument::fromJson ( exactIntegers ( json ) ).object (), workflow );
    if ( graph.isEmpty () )
        return {};
    auto ids = graph.keys ();
    std::sort (
        ids.begin (),
        ids.end (),
        [] ( const QString& a, const QString& b )
        {
            return a.size () == b.size () ? a < b : a.size () < b.size ();
        }
    );
    PromptData result{ workflow ? "ComfyUI · 可视工作流" : "ComfyUI · 节点参数", json, {} };
    auto       append = [ & ] ( PromptStage stage )
    {
        if ( !stage.positive.isEmpty () || !stage.negative.isEmpty () )
            result.stages.append ( std::move ( stage ) );
        return result.stages.size () >= 32 || result.bytes () > 4 * 1024 * 1024;
    };
    bool hasSampler = false;
    for ( const auto& id : std::as_const ( ids ) )
    {
        const auto n = graph.value ( id );
        if ( !n.type.contains ( "Sampler", Qt::CaseInsensitive )
             || !(
                 n.inputs.contains ( "positive" ) || n.inputs.contains ( "negative" ) || n.inputs.contains ( "guider" )
             ) )
            continue;
        hasSampler = true;
        if ( append ( Resolver{ graph }.stage ( id ) ) )
            break;
    }
    if ( !hasSampler )
    {
        for ( const auto& id : std::as_const ( ids ) )
        {
            const auto n = graph.value ( id );
            if ( !textNode ( n ) )
                continue;
            // Without a sampler connection the direction cannot be inferred.
            PromptStage s;
            s.undirected = true;
            s.title      = ( n.title.isEmpty () ? n.type : n.title ) + "  #" + id;
            s.positive   = Resolver{ graph }.text ( QJsonArray{ id, 0 }, false );
            if ( append ( std::move ( s ) ) )
                break;
        }
    }
    return result.empty () ? PromptData{} : result;
}
} // namespace view
