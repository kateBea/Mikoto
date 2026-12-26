//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

using Mikoto;

/// <summary>Logs every physics message its actor receives, so the Physics_Callbacks demo shows when
/// each one runs. Stay messages log at most once a second per other actor.</summary>
public sealed class CallbackLogger : Behaviour
{
    private const float StayLogSeconds = 1.0f;
    private const float GroundedLogSeconds = 1.0f;

    [Tooltip("The name the log lines start with.")]
    public string Label = "Actor";

    [Tooltip("The player: also shows the newest event and prints, once a second, whether it stands on something.")]
    public bool IsPlayer;

    private readonly Dictionary<(bool Trigger, ulong Other), double> _nextStayLog = [];
    private CharacterController? _character;
    private double _nextGroundedLog = GroundedLogSeconds;

    // The newest line of any actor, for the interface.
    private static string s_last = "Nothing yet";

    private ulong Id => Actor.Reference.Actor;

    private void Awake()
    {
        if (IsPlayer)
        {
            _character = GetComponent<CharacterController>();
            s_last = "Nothing yet";
            Demo.AddControls(panel => panel.Readout("Last event", () => s_last));
        }

        Debug.Log($"[{Label}] Awake ({Id})");
    }

    private void Update()
    {
        if (_character is not null && Time.Elapsed >= _nextGroundedLog)
        {
            Debug.Log($"[{Label}] Update / grounded: {_character.IsGrounded}");
            _nextGroundedLog = Time.Elapsed + GroundedLogSeconds;
        }
    }

    private void OnCollisionEnter(Collision collision) => Report("OnCollisionEnter", collision.Actor);

    private void OnCollisionStay(Collision collision) => ReportStay("OnCollisionStay", collision.Actor, false);

    private void OnCollisionExit(Collision collision)
    {
        Forget(collision.Actor, false);
        Report("OnCollisionExit", collision.Actor);
    }

    private void OnTriggerEnter(Collider other) => Report("OnTriggerEnter", other.Actor);

    private void OnTriggerStay(Collider other) => ReportStay("OnTriggerStay", other.Actor, true);

    private void OnTriggerExit(Collider other)
    {
        Forget(other.Actor, true);
        Report("OnTriggerExit", other.Actor);
    }

    private void OnDestroy() => Debug.Log($"[{Label}] OnDestroy ({Id})");

    private void Report(string message, Actor? other)
    {
        s_last = $"{Label}: {message}\n{other?.Name ?? "none"}";
        Debug.Log($"[{Label}] {message} / other: {other?.Name ?? "none"} ({other?.Reference.Actor ?? 0})");
    }

    private void ReportStay(string message, Actor? other, bool trigger)
    {
        var key = (trigger, other?.Reference.Actor ?? 0);

        if (!_nextStayLog.TryGetValue(key, out double next) || Time.Elapsed >= next)
        {
            Report(message, other);
            _nextStayLog[key] = Time.Elapsed + StayLogSeconds;
        }
    }

    private void Forget(Actor? other, bool trigger) => _nextStayLog.Remove((trigger, other?.Reference.Actor ?? 0));
}
