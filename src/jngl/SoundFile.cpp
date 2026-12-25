// Copyright 2019-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#include "SoundFile.hpp"

#include "../Sound.hpp"
#include "../audio.hpp"
#include "../audio/constants.hpp"
#include "../audio/dr_mp3.h"
#include "../audio/effect/pitch.hpp"
#include "../audio/effect/volume.hpp"
#include "../audio/engine.hpp"
#include "../audio/mixer.hpp"
#include "../log.hpp"
#include "../main.hpp"
#include "Channel.hpp"

#include <cassert>
#include <chrono>
#include <stdexcept>

#define OV_EXCLUDE_STATIC_CALLBACKS
#include <vorbis/vorbisfile.h>

#ifdef ANDROID
#include "../android/fopen.hpp"
#endif

namespace jngl {

namespace {

bool endsWithIgnoreCase(std::string_view str, std::string_view suffix) {
	if (str.size() < suffix.size()) {
		return false;
	}
	for (size_t i = 0; i < suffix.size(); ++i) {
		char a = str[str.size() - suffix.size() + i];
		char b = suffix[i];
		if (a >= 'A' && a <= 'Z') {
			a = static_cast<char>(a - 'A' + 'a');
		}
		if (b >= 'A' && b <= 'Z') {
			b = static_cast<char>(b - 'A' + 'a');
		}
		if (a != b) {
			return false;
		}
	}
	return true;
}

void resampleToEngineFrequency(std::vector<float>& samples, const int sampleRate) {
	if (sampleRate == jngl::audio::frequency) {
		return;
	}
	const float resampleFactor =
	    static_cast<float>(jngl::audio::frequency) / static_cast<float>(sampleRate);
	auto newSize = static_cast<size_t>(static_cast<float>(samples.size()) * resampleFactor);
	if (newSize % 2 != 0) {
		++newSize;
	}
	std::vector<float> resampledData(newSize);
	for (size_t i = 0; i < newSize / 2; ++i) {
		float originalIndex = static_cast<float>(i) / resampleFactor;
		auto index = static_cast<size_t>(originalIndex);
		const size_t maxIndex = (samples.size() >= 2) ? (samples.size() / 2 - 1) : 0;
		if (index > maxIndex) {
			index = maxIndex;
		}
		float fraction = originalIndex - static_cast<float>(index);
		{
			size_t originalLeftIndex = index * 2;
			const float b =
			    (originalLeftIndex + 2 < samples.size()) ? samples[originalLeftIndex + 2] : 0;
			resampledData[i * 2] = samples[originalLeftIndex] * (1.0f - fraction) + b * fraction;
		}
		{
			const size_t originalRightIndex = index * 2 + 1;
			const float b =
			    (originalRightIndex + 2 < samples.size()) ? samples[originalRightIndex + 2] : 0;
			resampledData[i * 2 + 1] =
			    samples[originalRightIndex] * (1.0f - fraction) + b * fraction;
		}
	}
	samples = std::move(resampledData);
}

void loadOgg(FILE* const f, const std::string& filename, std::vector<float>& out) {
	OggVorbis_File oggFile;
	if (ov_open(f, &oggFile, nullptr, 0) != 0) {
		fclose(f); // If [and only if] an ov_open() call fails, the application must explicitly
		           // fclose() the FILE * pointer itself.
		throw std::runtime_error("Could not open OGG file (" + filename + ").");
	}
	Finally cleanup([&oggFile]() {
		ov_clear(&oggFile); /* calls fclose */
	});

	const vorbis_info* const pInfo = ov_info(&oggFile, -1);

	// So that the vector neither has to grow (and copy what's been decoded so far) nor ends up with
	// spare capacity. If the length isn't known (e.g. the file isn't seekable), it just grows.
	if (const auto total = ov_pcm_total(&oggFile, -1); total > 0) {
		out.reserve(static_cast<size_t>(total) * 2 /* stereo */);
	}

	int bitStream;
	while (true) {
		float** buffer = nullptr;
		auto samples_read = ov_read_float(&oggFile, &buffer, 1024, &bitStream);
		if (samples_read == 0) {
			break;
		}
		if (samples_read < 0) {
			throw std::runtime_error("Error decoding OGG file (" + filename + ").");
		}

		size_t start = out.size();
		out.resize(start + samples_read * 2);
		for (size_t i = samples_read; i > 0;) {
			i -= 1;
			auto tmp = buffer[0][i];
			out[start + i * 2 + 0] = tmp;
			out[start + i * 2 + 1] = buffer[pInfo->channels == 1 ? 0 : 1][i];
		}
	}
	resampleToEngineFrequency(out, pInfo->rate);
}

void loadMp3(const std::string& filename, std::vector<float>& out) {
	drmp3_config config{};
	drmp3_uint64 frameCount = 0;
	float* pcm =
	    drmp3_open_file_and_read_pcm_frames_f32(filename.c_str(), &config, &frameCount, nullptr);
	if (pcm == nullptr) {
		throw std::runtime_error("Could not open MP3 file (" + filename + ").");
	}
	Finally cleanup([pcm]() { drmp3_free(pcm, nullptr); });

	if (config.channels == 1) {
		out.resize(static_cast<size_t>(frameCount) * 2);
		for (drmp3_uint64 i = 0; i < frameCount; ++i) {
			out[static_cast<size_t>(i) * 2 + 0] = pcm[i];
			out[static_cast<size_t>(i) * 2 + 1] = pcm[i];
		}
	} else if (config.channels == 2) {
		out.assign(pcm, pcm + frameCount * 2);
	} else {
		throw std::runtime_error("Unsupported channel count in MP3 file (" + filename + ").");
	}
	resampleToEngineFrequency(out, static_cast<int>(config.sampleRate));
}

} // namespace

Audio::Audio()
: mixer(std::make_shared<Mixer>()), pitchControl(audio::pitch(mixer)),
  volumeControl(std::make_shared<audio::VolumeControl>(pitchControl)), engine(volumeControl) {
}
Audio::~Audio() = default;

void Audio::increasePauseDeviceCount() {
	if (pauseDeviceCount == 0) {
		engine.setPause(true);
	}
	++pauseDeviceCount;
}

void Audio::decreasePauseDeviceCount() {
	assert(pauseDeviceCount > 0);
	--pauseDeviceCount;
	if (pauseDeviceCount == 0) {
		engine.setPause(false);
	}
}

void Audio::setPitch(float pitch) {
	pitchControl->pitch(pitch);
}
float Audio::getVolume() const {
	return volumeControl->gain();
}
void Audio::setVolume(float volume) {
	volumeControl->gain(volume);
}

Channel& Audio::getMainChannel() {
	if (!mainChannel) {
		mainChannel = std::make_unique<Channel>();
	}
	return *mainChannel;
}

void Audio::registerChannel(std::shared_ptr<Stream> stream) {
	this->mixer->add(std::move(stream));
}

void Audio::unregisterChannel(const Stream& stream) {
	mixer->remove(&stream);
}

void Audio::step() {
	engine.step();
}

namespace {

std::chrono::milliseconds lengthOf(const std::vector<float>& samples) {
	return std::chrono::milliseconds{ samples.size() * 1000 / jngl::audio::frequency /
		                              2 /* stereo */ };
}

} // namespace

SoundFile::SoundFile(const std::string& filename, std::launch policy)
: buffer(std::make_shared<std::vector<float>>()) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
	// Without -pthread there are no threads and std::launch::async would throw std::system_error.
	// Decode right away instead, so that isLoaded() is true afterwards like it would be eventually.
	const bool decodeNow = (policy & std::launch::async) == std::launch::async;
	policy = std::launch::deferred;
#endif
	// Into its own std::shared_ptr of the buffer, which is still there should this SoundFile be
	// moved from in the meantime
	loader = std::async(policy, [filename, buffer = buffer]() {
		if (endsWithIgnoreCase(filename, ".mp3")) {
			loadMp3(filename, *buffer);
		} else {
#ifdef _WIN32
			FILE* const f = fopen(filename.c_str(), "rb");
#else
			FILE* const f = fopen(filename.c_str(), "rbe");
#endif
			if (f == nullptr) {
				throw std::runtime_error("File not found (" + filename + ").");
			}
			loadOgg(f, filename, *buffer);
		}

		internal::debug("Decoded {} ({:.2f} MB, {})", filename,
		                static_cast<double>(buffer->size()) * sizeof(float) / 1024. / 1024.,
#if !defined(__APPLE__) /* FIXME: Remove when AppleClang's libc++ supports this C++20 feature */   \
    && defined(__GNUC__) && __GNUC__ > 13 // Ubuntu 22.04's GCC doesn't fully support C++20
		                std::chrono::duration_cast<std::chrono::seconds>(lengthOf(*buffer))
#else
		                "unknown length"
#endif
		);
	}).share();
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
	if (decodeNow) {
		loader.wait(); // doesn't throw, load() rethrows should decoding have failed
	}
#endif
}

SoundFile::~SoundFile() = default;
SoundFile::SoundFile(SoundFile&& other) noexcept {
	*this = std::move(other);
}
SoundFile& SoundFile::operator=(SoundFile&& other) noexcept {
	sound = std::move(other.sound);
	buffer = std::move(other.buffer);
	loader = std::move(other.loader);
	return *this;
}

std::shared_ptr<SoundFile> SoundFile::get(std::string_view filename) {
	return Audio::handle().getSoundFile(filename, std::launch::async);
}

void SoundFile::play() {
	play(Channel::main());
}

void SoundFile::play(Channel& channel) {
	load();
	auto tmp = std::make_shared<Sound>(buffer);
	channel.play(tmp);
	sound = tmp;
}

void SoundFile::stop() {
	stop(Channel::main());
}

void SoundFile::stop(Channel& channel) {
	if (auto sound_ = sound.lock()) {
		channel.stop(sound_);
		sound.reset();
	}
}

bool SoundFile::isPlaying() {
	if (auto sound_ = sound.lock()) {
		return sound_->isPlaying();
	}
	return false;
}

void SoundFile::loop() {
	loop(Channel::main());
}

void SoundFile::loop(Channel& channel) {
	load();
	if (auto sound_ = sound.lock()) {
		if (sound_->isLooping()) {
			return;
		}
	}
	auto tmp = std::make_shared<Sound>(buffer);
	tmp->loop();
	sound = tmp;
	channel.play(std::move(tmp));
}

SoundPanning SoundFile::playWithPanning() {
	return playWithPanning(Channel::main());
}

SoundPanning SoundFile::playWithPanning(Channel& channel) {
	load();
	return { buffer, channel, false };
}

SoundPanning SoundFile::loopWithPanning() {
	return loopWithPanning(Channel::main());
}

SoundPanning SoundFile::loopWithPanning(Channel& channel) {
	load();
	return { buffer, channel, true };
}

void SoundFile::setVolume(float v) {
	if (auto sound_ = sound.lock()) {
		sound_->setVolume(v);
	}
}

void SoundFile::load() {
	if (loader.valid()) {
		loader.get(); // which throws again each time, should it have failed
	}
}

bool SoundFile::isLoaded() const {
	return !loader.valid() || loader.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

std::chrono::milliseconds SoundFile::length() const {
	if (loader.valid()) {
		loader.get();
	}
	return lengthOf(*buffer);
}

float SoundFile::progress() const {
	if (auto sound_ = sound.lock()) {
		return sound_->progress();
	}
	return 0;
}

std::span<float> SoundFile::getSamples() {
	load();
	return *buffer;
}

std::shared_ptr<SoundFile> Audio::getSoundFileIfLoaded(std::string_view filename) {
	auto i = soundFiles.find(filename);
	if (i == soundFiles.end()) {
		FILE* file = fopen((pathPrefix + std::string(filename)).c_str(), "rb");
		if (!file) {
			throw std::runtime_error("File not found (" + std::string(filename) + ").");
		}
		fclose(file);
		return nullptr;
	}
	return i->second;
}

std::shared_ptr<SoundFile> Audio::getSoundFile(std::string_view filename, std::launch policy) {
	if (auto soundFile = getSoundFileIfLoaded(filename)) { // sound hasn't been loaded yet?
		return soundFile;
	}
	return soundFiles
	    .emplace(filename, std::make_shared<SoundFile>(pathPrefix + std::string(filename), policy))
	    .first->second;
}

SoundFile& play(const std::string& filename) {
	auto soundFile = Audio::handle().getSoundFile(filename, std::launch::deferred);
	soundFile->play();
	return *soundFile;
}

void stop(const std::string& filename) {
	if (auto sound = Audio::handle().getSoundFileIfLoaded(filename)) {
		sound->stop();
	}
}

Finally loadSound(std::string_view filename) {
	return Finally([soundFile = SoundFile::get(filename)]() { soundFile->load(); });
}

bool isPlaying(const std::string& filename) {
	const auto soundFile = Audio::handle().getSoundFileIfLoaded(filename);
	return soundFile && soundFile->isPlaying();
}

std::shared_ptr<SoundFile> loop(const std::string& filename) {
	auto tmp = Audio::handle().getSoundFile(filename, std::launch::deferred);
	tmp->loop();
	return tmp;
}

void setPlaybackSpeed(float speed) {
	Audio::handle().setPitch(speed);
}

float getVolume() {
	return Audio::handle().getVolume();
}

void setVolume(float volume) {
	Audio::handle().setVolume(volume);
}

Finally pauseAudio() {
	if (auto audio = Audio::handleIfAlive()) {
		audio->increasePauseDeviceCount();
		return Finally([audio]() {
			// The Audio singleton might have been destroyed in the meantime, e.g. on Android when
			// the activity gets destroyed while the app is paused:
			if (Audio::handleIfAlive() == audio) {
				audio->decreasePauseDeviceCount();
			}
		});
	}
	return Finally(nullptr); // FIXME: This is a bug if the Finally lives so long that the Audio
	                         // object is created in time
}

Audio& GetAudio() {
	return Audio::handle();
}

} // namespace jngl
