import Combine
import Foundation
import GroupActivities

@available(iOS 15, macOS 12, tvOS 15, *)
private struct SharedGame: GroupActivity {
	let game: String
	let title: String

	static var activityIdentifier: String {
		(Bundle.main.bundleIdentifier ?? "local") + ".shared-game"
	}

	var metadata: GroupActivityMetadata {
		var metadata = GroupActivityMetadata()
		metadata.title = title
		metadata.type = .generic
		// Xcode 26's macOS SDK lacks this member despite its runtime availability.
		#if compiler(>=6.4)
		if #available(iOS 16.2, macOS 13.1, tvOS 16.2, *) {
			metadata.type = .playTogether
		}
		#endif
		return metadata
	}
}

@available(iOS 15, macOS 12, tvOS 15, *)
@MainActor
@objc(PurrSharePlay)
public final class PurrSharePlay: NSObject {
	private typealias Session = GroupSession<SharedGame>
	public typealias Completion = (String, String, NSError?) -> Void
	private static var observer: GroupStateObserver?
	private static var watching: Task<Void, Never>?
	private static var listening: Task<Void, Never>?
	private static var activating: Task<Void, Never>?
	private static var changed: ((String, String, [String], Data) -> Void)?
	private static var session: Session?
	private static var messenger: GroupSessionMessenger?
	private static var monitors: [Task<Void, Never>] = []
	private static var generation = 0

	@objc public static func start(_ handler: @escaping (String, String, [String], Data) -> Void) {
		guard watching == nil else { return }
		let source = GroupStateObserver()
		observer = source
		changed = handler
		watching = Task {
			for await eligible in source.$isEligibleForGroupSession.values {
				guard !Task.isCancelled else { break }
				handler("eligibility", eligible ? "yes" : "no", [], Data())
			}
		}
		listening = Task {
			for await incoming in SharedGame.sessions() {
				guard !Task.isCancelled else { break }
				if incoming.id == session?.id { continue }
				if let previous = session {
					clear(leave: true)
					handler("ended", previous.id.uuidString, ["Another activity replaced this session."], Data())
				}
				observe(incoming)
			}
		}
	}

	private static func clear(leave: Bool) {
		let previous = session
		session = nil
		messenger = nil
		for monitor in monitors { monitor.cancel() }
		monitors.removeAll()
		if leave { previous?.leave() }
	}

	private static func observe(_ current: Session) {
		session = current
		let channel = GroupSessionMessenger(session: current)
		messenger = channel
		monitors.append(Task {
			for await (data, context) in channel.messages(of: Data.self) {
				guard !Task.isCancelled, session === current else { break }
				changed?("message", current.id.uuidString, [context.source.id.uuidString], data)
			}
		})
		monitors.append(Task {
			for await participants in current.$activeParticipants.values {
				guard !Task.isCancelled, session === current else { break }
				changed?("participants", current.id.uuidString, participants.map { $0.id.uuidString }.sorted(), Data())
			}
		})
		monitors.append(Task {
			for await state in current.$state.values {
				guard !Task.isCancelled, session === current else { break }
				switch state {
				case .waiting:
					changed?("waiting", current.id.uuidString, [], Data())
				case .joined:
					changed?("joined", current.id.uuidString, [], Data())
				case .invalidated(let reason):
					clear(leave: false)
					changed?("ended", current.id.uuidString, [reason.localizedDescription], Data())
					return
				@unknown default:
					break
				}
			}
		})
	}

	@objc public static func stop() {
		generation += 1
		activating?.cancel()
		activating = nil
		watching?.cancel()
		watching = nil
		listening?.cancel()
		listening = nil
		observer = nil
		changed = nil
		clear(leave: true)
	}

	@objc public static func eligible() -> Bool {
		observer?.isEligibleForGroupSession == true
	}

	@objc public static func details() -> [String: Any] {
		guard let current = session else { return [:] }
		return [
			"id": current.id.uuidString, "activity": current.activity.game, "title": current.activity.title,
			"local": current.localParticipant.id.uuidString, "joined": current.state == .joined,
			"participants": current.activeParticipants.map { $0.id.uuidString }.sorted()
		]
	}

	@objc public static func activate(_ identifier: String, title: String, done: @escaping Completion) {
		guard eligible() else { return done("ineligible", "SharePlay is not currently available for this group.", nil) }
		guard session == nil, activating == nil else { return done("busy", "There is already an activity.", nil) }
		let activity = SharedGame(game: identifier, title: title)
		let request = generation
		activating = Task {
			defer { if request == generation { activating = nil } }
			let choice = await activity.prepareForActivation()
			guard !Task.isCancelled else { return done("cancelled", "SharePlay stopped.", nil) }
			switch choice {
			case .activationPreferred:
				do {
					let shared = try await activity.activate()
					guard !Task.isCancelled, shared else { return done("cancelled", "The activity was not shared.", nil) }
					done("", "", nil)
				} catch {
					done("failed", error.localizedDescription, error as NSError)
				}
			case .activationDisabled:
				done("disabled", "The player chose to play individually.", nil)
			case .cancelled:
				done("cancelled", "The player cancelled the activity.", nil)
			@unknown default:
				done("unavailable", "Unknown SharePlay activation response.", nil)
			}
		}
	}

	@objc public static func join() -> Bool {
		guard let current = session, current.state == .waiting else { return false }
		current.join()
		return true
	}

	@objc public static func leave(_ everyone: Bool) -> Bool {
		guard let current = session else { return false }
		if everyone {
			guard current.state == .joined else { return false }
			current.end()
		} else {
			current.leave()
		}
		clear(leave: false)
		changed?("ended", current.id.uuidString, [], Data())
		return true
	}

	@objc public static func send(_ data: Data, recipient: String, done: @escaping Completion) {
		guard let current = session, current.state == .joined, let channel = messenger else {
			return done("not_joined", "Join the activity before sending messages.", nil)
		}
		let targets: Participants
		if recipient.isEmpty {
			targets = .all
		} else if let player = current.activeParticipants.first(where: { $0.id.uuidString == recipient }) {
			targets = .only(player)
		} else {
			return done("not_found", "This participant is no longer active.", nil)
		}
		Task {
			guard session === current else { return done("session_changed", "The activity changed.", nil) }
			do {
				try await channel.send(data, to: targets)
				guard session === current else { return done("session_changed", "The activity changed.", nil) }
				done("", "", nil)
			} catch {
				done("failed", error.localizedDescription, error as NSError)
			}
		}
	}
}
