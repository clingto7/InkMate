# ADR-0001: Product direction and prototype boundary

- **Status:** Accepted; prototype assumptions remain subject to student testing
- **Date:** 2026-12-09

## Context

The team is considering the 20th National College Student Software Innovation Contest, especially the track “AI Empowering Learning Productivity — Scenario Innovation for Mobile Terminals.” The contest brief calls out classroom and independent learning, handwriting, learning-process feedback, interactive practice, and continuity across devices. The scoring criteria emphasize a real user need, a differentiated experience, a complete interaction loop, engineering quality, and validation with real users.

A pen tablet offers a distinctive way to express handwritten work, equations, diagrams, and uncertainty. A generic handwriting-to-text interface followed by ordinary chatbot Q&A would not make that interaction distinctive enough.

## Decision

Build **墨伴（InkMate）**, a handwriting-first AI learning application for university students. The initial product hypothesis is that an AI tutor can understand a learner's handwritten problem-solving steps, identify where they are stuck, offer a targeted hint or visual annotation, and adapt to the learner's next attempt.

The first prototype will:

1. Focus on one real learning scenario involving handwritten problem solving and step-by-step tutoring. The specific course and task will be chosen after student discovery.
2. Run first on macOS with a conventional screenless pen tablet connected to the Mac. The tablet is an input peripheral; the Mac display shows the canvas and AI response.
3. Use commercially available hardware and existing drivers. Custom tablet hardware or firmware is outside the first prototype's scope.
4. Keep the software architecture open to other desktop platforms. Explore a companion or continuation experience on a phone or another device so the product has a credible mobile and cross-device learning story.
5. Keep the learner in control: show what the AI inferred, allow corrections, offer hints before full solutions, and let the learner decide when to submit or request help.

## Cross-platform boundary

macOS is the first prototype platform, not a product lock-in. Windows is the first cross-platform validation target, including an early check that the tablet's pen position, pressure, eraser, and mapping reach the application on a teammate's Windows machine. Keep stroke capture and saved work behind a platform-neutral model (normalized coordinates, pressure/tilt where available, tool/button state, timestamps, and stroke boundaries); do not make a single OS-specific drawing format the canonical project format.

Android is a later exploration. Although XPPen lists Android compatibility and OTG connection for the Deco 01 V3, Android's own input guidance warns that USB drawing-tablet input may not be delivered to ordinary apps on some devices. Validate the exact tablet, Android device, and app stack before treating Android as a supported handwriting-input platform.

On 2026-12-10 the team confirmed **XPPen Deco 01 V3** as the first prototype tablet. Its 10 × 6.25 inch active area is suitable for testing handwritten work; XPPen publishes a macOS driver, and OpenTabletDriver lists the model as supported. Start with the manufacturer driver on macOS and Windows. Pen events and mapping on each platform remain to be checked with the physical tablet.

The agent receives live page context as the learner writes. Local background OCR updates tentative line transcriptions alongside their originating strokes. The learner can keep writing while the agent observes, and chooses when to request feedback.

The first desktop interaction to prototype is an explicit lasso gesture that produces a one-sentence margin note. Choosing **问墨伴** on that note opens a discussion anchored to the same strokes. Ordinary pen marks, including handwritten circles, stay on the page as ink.

## Contest fit and risk

The learning-productivity track explicitly encourages handwriting and learning-process feedback, so InkMate has a clear thematic fit. A pen tablet itself is a peripheral rather than a standalone mobile terminal. A Mac-only desktop application could therefore appear weaker against the track's mobile-terminal framing. The product should be presented as a cross-device learning application with a novel pen-input surface, and the team should validate how to continue a learning session on a phone or other device.

## Validation

Test the prototype with students working on real course material. Check:

- whether handwriting and equations are captured correctly enough to support tutoring;
- whether the AI identifies the learner's actual sticking point instead of merely restating the prompt;
- whether targeted hints help learners make the next step themselves;
- whether students can correct AI misunderstandings and control the amount of help;
- whether the workflow supports resuming or reviewing the learning session on another device.

## Consequences

- The first milestone is an interaction prototype, not a general-purpose classroom platform.
- AI-generated answers should be grounded in the learner's work and visible course context, with uncertainty made clear.
- Device selection should prioritize Mac compatibility, useful writing area, and a viable open driver path; custom firmware is not a requirement.
- Broader subjects, classroom recording, collaboration, and mobile implementation remain open until the core tutoring loop is validated.
