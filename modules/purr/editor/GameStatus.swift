// Compiled into both targets so the game and extension agree on the data format.
import ActivityKit
import AppIntents
import SwiftUI
import WidgetKit

private struct Snapshot: Codable {
    var title: String
    var detail: String
    var link: String
}

private enum StatusStore {
    static let group = "__PURR_GROUP__"
    static let kind = "GameStatus"
    static var file: URL? {
        FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: group)?
            .appendingPathComponent("game-status.json")
    }
    static var selection: URL? {
        file?.deletingLastPathComponent().appendingPathComponent("game-selection.txt")
    }
    static var selected: String? {
        guard let selection else { return nil }
        return try? String(contentsOf: selection, encoding: .utf8)
    }
    static var entries: [Snapshot] {
        guard let file, let data = try? Data(contentsOf: file),
              let entries = try? JSONDecoder().decode([Snapshot].self, from: data) else { return [] }
        return entries
    }
}

@available(iOS 16.1, *)
struct GameActivity: ActivityAttributes {
    struct ContentState: Codable, Hashable {
        var detail: String
        var progress: Double
    }
    let title: String
    let link: String
}

@available(iOS 16, *)
struct GameDestination: AppEntity {
    static var typeDisplayRepresentation: TypeDisplayRepresentation = "Game destination"
    static var defaultQuery = Destinations()
    let id: String
    let title: String
    var displayRepresentation: DisplayRepresentation { .init(title: "\(title)") }
}

@available(iOS 16, *)
struct Destinations: EntityQuery {
    func entities(for identifiers: [String]) async throws -> [GameDestination] {
        try await suggestedEntities().filter { identifiers.contains($0.id) }
    }

    func suggestedEntities() async throws -> [GameDestination] {
        StatusStore.entries.map { GameDestination(id: $0.link, title: $0.title) }
    }
}

@available(iOS 16, *)
struct ReadGameStatus: AppIntent {
    static var title: LocalizedStringResource = "Read game status"
    @Parameter(title: "Destination") var destination: GameDestination
    func perform() async throws -> some IntentResult & ReturnsValue<String> {
        guard let entry = StatusStore.entries.first(where: { $0.link == destination.id }) else {
            throw CocoaError(.fileReadNoSuchFile)
        }
        return .result(value: entry.detail)
    }
}

#if PURR_WIDGET
private struct Card: TimelineEntry {
    let date = Date()
    var item: Snapshot?
}

private struct Provider: TimelineProvider {
    func placeholder(in context: Context) -> Card { Card(item: nil) }
    func getSnapshot(in context: Context, completion: @escaping (Card) -> Void) {
        completion(Card(item: StatusStore.entries.first))
    }
    func getTimeline(in context: Context, completion: @escaping (Timeline<Card>) -> Void) {
        let entries = StatusStore.entries
        let selected = StatusStore.selected
        let item = entries.first { $0.link == selected } ?? entries.first
        completion(Timeline(entries: [Card(item: item)], policy: .never))
    }
}

@available(iOS 17, *)
struct NextDestination: AppIntent {
    static var title: LocalizedStringResource = "Show next game destination"
    func perform() async throws -> some IntentResult {
        let items = StatusStore.entries
        guard let selection = StatusStore.selection, !items.isEmpty else {
            throw CocoaError(.fileReadNoSuchFile)
        }
        let selected = StatusStore.selected
        let index = items.firstIndex { $0.link == selected } ?? 0
        try items[(index + 1) % items.count].link.write(to: selection, atomically: true, encoding: .utf8)
        return .result()
    }
}

private struct CardView: View {
    let card: Card
    var body: some View {
        VStack(alignment: .leading) {
            Text(card.item?.title ?? "Open game").font(.headline)
            if let item = card.item { Text(item.detail).privacySensitive() }
            if #available(iOS 17, *), StatusStore.entries.count > 1 {
                Button(intent: NextDestination()) { Label("Next", systemImage: "arrow.right") }
            }
        }.widgetURL(card.item.flatMap { URL(string: $0.link) })
    }
}

struct StatusWidget: Widget {
    var body: some WidgetConfiguration {
        StaticConfiguration(kind: StatusStore.kind, provider: Provider()) { card in
            if #available(iOS 17, *) {
                CardView(card: card).containerBackground(.background, for: .widget)
            } else {
                CardView(card: card).padding()
            }
        }
        .configurationDisplayName("Game status")
        .description("See the latest update and return to your game.")
        .supportedFamilies([.systemSmall, .systemMedium, .systemLarge])
    }
}

@available(iOS 16.1, *)
struct LiveStatus: Widget {
    var body: some WidgetConfiguration {
        ActivityConfiguration(for: GameActivity.self) { context in
            VStack(alignment: .leading) {
                Text(context.attributes.title).font(.headline)
                Text(context.state.detail)
                ProgressView(value: context.state.progress)
            }.padding().widgetURL(URL(string: context.attributes.link))
        } dynamicIsland: { context in
            DynamicIsland {
                DynamicIslandExpandedRegion(.leading) { Text(context.attributes.title) }
                DynamicIslandExpandedRegion(.bottom) {
                    Text(context.state.detail)
                    ProgressView(value: context.state.progress)
                }
            } compactLeading: {
                Image(systemName: "gamecontroller")
            } compactTrailing: {
                Text(context.state.progress, format: .percent.precision(.fractionLength(0)))
            } minimal: {
                Image(systemName: "gamecontroller")
            }.widgetURL(URL(string: context.attributes.link))
        }
    }
}

@main
struct GameWidgets: WidgetBundle {
    var body: some Widget {
        StatusWidget()
        if #available(iOS 16.1, *) { LiveStatus() }
    }
}
#else
@available(iOS 16, *)
struct ContinueGame: AppIntent {
    static var title: LocalizedStringResource = "Continue game"
    static var openAppWhenRun: Bool { true }
    @Parameter(title: "Destination") var destination: GameDestination
    @MainActor func perform() async throws -> some IntentResult {
        guard StatusStore.entries.contains(where: { $0.link == destination.id }) else {
            throw CocoaError(.fileReadNoSuchFile)
        }
        GameSurfaceBridge.pending.append(destination.id)
        NotificationCenter.default.post(name: .init("PurrGameDestination"), object: nil)
        return .result()
    }
}

@available(iOS 16, *)
struct GameShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: ContinueGame(), phrases: ["Continue in \(.applicationName)"],
                    shortTitle: "Continue game", systemImageName: "gamecontroller")
        AppShortcut(intent: ReadGameStatus(), phrases: ["Read my status in \(.applicationName)"],
                    shortTitle: "Read game status", systemImageName: "list.bullet")
    }
}

@objc(PurrGameSurfaceBridge) @MainActor final class GameSurfaceBridge: NSObject {
    static var pending = [String]()
    @objc static func takeLinks() -> [String] {
        defer { pending.removeAll() }
        return pending
    }
    @objc static func reload() {
        WidgetCenter.shared.reloadTimelines(ofKind: StatusStore.kind)
        if #available(iOS 16, *) { GameShortcuts.updateAppShortcutParameters() }
    }
    @objc static func enabled() -> Bool {
        if #available(iOS 16.2, *) { return ActivityAuthorizationInfo().areActivitiesEnabled }
        return false
    }
    @objc static func activities() -> [[String: Any]] {
        guard #available(iOS 16.2, *) else { return [] }
        return Activity<GameActivity>.activities.map {
            ["id": $0.id, "title": $0.attributes.title, "link": $0.attributes.link,
             "detail": $0.content.state.detail, "progress": $0.content.state.progress,
             "state": String(describing: $0.activityState), "push_token": $0.pushToken ?? Data()]
        }
    }
    @objc static func perform(_ input: [String: Any], reply: @escaping ([String: Any]) -> Void) {
        guard #available(iOS 16.2, *) else { reply(["error": "unsupported"]); return }
        let state = GameActivity.ContentState(detail: input["detail"] as? String ?? "",
                                              progress: input["progress"] as? Double ?? 0)
        let content = ActivityContent(state: state, staleDate: nil)
        if let id = input["id"] as? String {
            guard let activity = Activity<GameActivity>.activities.first(where: { $0.id == id }) else {
                reply(["error": "missing"]); return
            }
            Task {
                if input["end"] as? Bool == true {
                    await activity.end(content, dismissalPolicy: .default)
                } else {
                    await activity.update(content)
                }
                reply(["id": id])
            }
        } else {
            guard enabled() else { reply(["error": "denied"]); return }
            let attributes = GameActivity(title: input["title"] as? String ?? "", link: input["link"] as? String ?? "")
            do {
                let activity = try Activity.request(attributes: attributes, content: content,
                                                    pushType: input["remote"] as? Bool == true ? .token : nil)
                reply(["id": activity.id])
            } catch {
                reply(["error": "failed", "message": error.localizedDescription])
            }
        }
    }
}
#endif
