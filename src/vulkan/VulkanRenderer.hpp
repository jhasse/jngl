// Copyright 2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

/// Vulkan backend, see GpuBackend.hpp.
///
/// A 2D backend for the desktop SDL3 platform and Android, which draws JNGL's shapes, sprites and
/// text, into the window or FrameBuffers (multisampled or HDR, too), also with ShaderPrograms,
/// whose GLSL is compiled to SPIR-V at build time, see ShaderCompiler.hpp and
/// jngl_compile_shaders() in CMakeLists.txt.
/// @file
#pragma once

#include "../gpu/GpuScissor.hpp"
#include "../Renderer.hpp"
#include "../jngl/Mat4.hpp"
#include "../jngl/Rgb.hpp"
#include "../jngl/TextureFilter.hpp"
#include "../spirv/DrawUniforms.hpp"
#include "../spirv/ShaderCompiler.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <vulkan/vulkan.h>

#ifdef __ANDROID__
struct ANativeWindow;
#else
struct SDL_Window;
#endif

namespace jngl {

/// GPU resources backing a jngl::Texture on the Vulkan backend. Created and destroyed through
/// VulkanRenderer; owned by jngl::Texture.
struct VulkanTexture {
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView view = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	/// Of \a sampler, see Sprite::setTextureFilter. Mipmaps are sampled like \a minFilter.
	VkFilter minFilter = VK_FILTER_LINEAR;
	VkFilter magFilter = VK_FILTER_LINEAR;
	VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE; ///< that descriptorSet is from
	int width = 0;
	int height = 0;
	uint32_t mipLevels = 1;
};

/// GPU resources backing a jngl::FrameBuffer on the Vulkan backend: a color image that can be both
/// rendered into and sampled (\a color), plus the VkFramebuffer that targets it.
///
/// An anti-aliased one also has a multisampled image, which is drawn into instead while
/// anti-aliasing is enabled. Its last drawing pass resolves into \a color, while passes
/// interrupted by a nested FrameBuffer only preserve the samples for later drawing.
struct VulkanFramebuffer {
	VulkanTexture color;
	/// The other filtering mode, sharing color's image. Owns only its sampler and descriptor set.
	VulkanTexture alternateFilter;
	VkFramebuffer framebuffer = VK_NULL_HANDLE;
	int width = 0;
	int height = 0;

	VkImage msaaImage = VK_NULL_HANDLE; ///< VK_NULL_HANDLE if it isn't anti-aliased
	VkDeviceMemory msaaMemory = VK_NULL_HANDLE;
	VkImageView msaaView = VK_NULL_HANDLE;
	/// msaaImage and color, see OffscreenRenderPasses::msaa and OffscreenRenderPasses::resolve
	VkFramebuffer msaaFramebuffer = VK_NULL_HANDLE;
	/// Only msaaImage, for copying color into it, see OffscreenRenderPasses::expand
	VkFramebuffer expandFramebuffer = VK_NULL_HANDLE;
	/// Whether color has been drawn into directly (while anti-aliasing was disabled), so that
	/// msaaImage has to get its pixels before it's drawn into again
	bool samplesStale = false;
	/// Whether msaaImage has been drawn into since it was last resolved into color
	bool resolvePending = false;
	/// Whether its images have 16-bit float channels (VulkanRenderer::hdrFormat)
	bool hdr = false;
};

/// The kinds of render passes there are pipelines for, as a pipeline only works with render passes
/// that have the same color format and number of samples: 8-bit (the swapchain's format, also used
/// by FrameBuffers) or 16-bit float (HDR FrameBuffers), each without or with MSAA
enum class PassKind : uint8_t { Ldr, LdrMsaa, Hdr, HdrMsaa };
constexpr size_t passKindCount = 4;

/// How a pipeline blends what it draws with what's already there, see
/// VulkanRenderer::blendVariant()
enum class BlendVariant : uint8_t {
	Composite, ///< alpha composited, too; the default on the window, see BlendMode::Composite
	Premultiplied, ///< see BlendMode::Premultiplied
	Replace, ///< see jngl::disableBlending()
	AddAlpha, ///< alpha added up; the default while a FrameBuffer's in use, like on OpenGL
	Additive, ///< see BlendMode::Additive
	PremultipliedAdditive, ///< see BlendMode::PremultipliedAdditive
	Multiply, ///< see BlendMode::Multiply
	Screen, ///< see BlendMode::Screen
	// Each of the above again in the same order, but writing only alpha, see
	// jngl::drawOnlyIntoAlphaChannel() and alphaOnly(). Like OpenGL's glColorMask, that doesn't
	// change whether and how it's blended.
	CompositeAlphaOnly,
	PremultipliedAlphaOnly,
	ReplaceAlphaOnly,
	AddAlphaAlphaOnly,
	AdditiveAlphaOnly,
	PremultipliedAdditiveAlphaOnly,
	MultiplyAlphaOnly,
	ScreenAlphaOnly,
};
constexpr size_t blendVariantCount = 16;

/// The BlendVariant that blends like \a variant, but writes only alpha
constexpr BlendVariant alphaOnly(const BlendVariant variant) {
	return static_cast<BlendVariant>(static_cast<size_t>(variant) + blendVariantCount / 2);
}
static_assert(alphaOnly(BlendVariant::Composite) == BlendVariant::CompositeAlphaOnly);
static_assert(alphaOnly(BlendVariant::Screen) == BlendVariant::ScreenAlphaOnly);

/// Whether \a variant writes only alpha, see alphaOnly()
constexpr bool isAlphaOnly(const BlendVariant variant) {
	return static_cast<size_t>(variant) >= blendVariantCount / 2;
}

/// Host-visible, persistently mapped vertex buffer that's appended to during a frame
struct DynamicVertexBuffer {
	VkBuffer buffer = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	void* mapped = nullptr;
	VkDeviceSize capacity = 0;
	VkDeviceSize used = 0;
};

/// Host-visible, persistently mapped ring of uniform blocks that's appended to during a frame, one
/// per draw whose uniforms don't fit into push constants, bound with a dynamic offset via
/// \a descriptorSet
struct DynamicUniformBuffer {
	VkBuffer buffer = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	void* mapped = nullptr;
	VkDeviceSize capacity = 0;
	VkDeviceSize used = 0;
	VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE; ///< that descriptorSet is from
};

/// GPU resources backing a jngl::ShaderProgram on the Vulkan backend: textured pipelines for each
/// blend variant × primitive topology, built from a user-supplied vertex/fragment shader pair, plus
/// a CPU-side copy of its uniforms (see ShaderProgram::setUniform). Each draw pushes them or copies
/// them into the per-frame dynamic UBO ring, so mid-frame setUniform changes (e.g. blur pass 0 then
/// 1) are visible to each draw.
struct VulkanShaderProgram {
	static constexpr uint32_t topologyCount = 4;
	/// For each BlendVariant and topology, see VulkanRenderer::pipelineIndex()
	static constexpr uint32_t pipelineCount = topologyCount * blendVariantCount;
	/// Indexed by PassKind. Each BlendVariant's are only built once it's used, see
	/// VulkanRenderer::ensureProgramPipelines(), from vertexSpirv and fragmentSpirv.
	mutable std::array<std::array<VkPipeline, pipelineCount>, passKindCount> pipelines{};
	std::vector<uint32_t> vertexSpirv;
	std::vector<uint32_t> fragmentSpirv;
	std::vector<ShaderUniform> uniforms;
	UniformBlock uniformBlock;
	/// Written by setActiveProgramUniform() while the program is in use
	mutable std::vector<uint8_t> uniformData;
};

class VulkanRenderer {
public:
#ifdef __ANDROID__
	/// Presents to \a window until releaseWindow() is called
	explicit VulkanRenderer(ANativeWindow* window);
#else
	/// \a window must have been created with the SDL_WINDOW_VULKAN flag.
	explicit VulkanRenderer(SDL_Window* window);
#endif
	~VulkanRenderer();
	VulkanRenderer(const VulkanRenderer&) = delete;
	VulkanRenderer& operator=(const VulkanRenderer&) = delete;
	VulkanRenderer(VulkanRenderer&&) = delete;
	VulkanRenderer& operator=(VulkanRenderer&&) = delete;

	/// Acquires a swapchain image and begins the render pass, whose load operation clears it to
	/// \a clearColor
	void beginFrame(Rgb clearColor);
	/// Ends the render pass, submits the command buffer and queues the image for presentation
	void endFrame();
	/// In framebuffer pixels, with the origin in the lower-left corner like on OpenGL
	void setViewport(int x, int y, int width, int height);
	/// Recreates the swapchain after the current frame
	void onResize(int width, int height);
	/// The size of the swapchain's images in pixels. On Android it's recreated by endFrame() when
	/// the window's size changes.
	[[nodiscard]] std::pair<int, int> getSwapchainSize() const;
	/// Destroys the surface and its swapchain, which need their window and its display: Android
	/// destroys the window when the app goes into the background, and SDL_Quit() closes the
	/// display before the Window and with it the renderer is destroyed, see WindowRelease in
	/// VulkanRenderer.cpp. Nothing's drawn from then on, on Android until setWindow() has been
	/// called. If a frame has begun, it's discarded, and on Android begun again by setWindow().
	void releaseWindow();
#ifdef __ANDROID__
	/// Presents to \a window from now on, after releaseWindow()
	void setWindow(ANativeWindow* window);
	/// Whether there's a window to present to, see releaseWindow()
	[[nodiscard]] bool hasWindow() const;
#endif
	/// The projection matrix that the built-in shaders use
	void setProjection(const Mat4&);
	/// See jngl::drawColored
	void drawColored(PrimitiveType, const float* xyVertices, std::size_t vertexCount,
	                 const Mat3& modelview, Rgba color);

	/// Draws a unit square (-0.5..0.5) with per-corner rounding (see jngl::drawRoundedRect).
	void drawRoundedRect(const Mat3& modelview, Rgba color, float sizeX, float sizeY, float topLeft,
	                     float topRight, float bottomLeft, float bottomRight);

	/// Create a texture from pixel data. \a format and \a type are the OpenGL enums JNGL already
	/// uses (GL_RGBA/GL_RGB/GL_BGR and GL_UNSIGNED_BYTE); pixels come either as \a rowPointers (one
	/// pointer per row) or as a single \a data block. Returns nullptr for unsupported formats.
	/// \param mipmap Generate a mipmap chain and sample it trilinearly when minified
	std::unique_ptr<VulkanTexture> createTexture(int width, int height, unsigned int format,
	                                             unsigned int type, const unsigned char* data,
	                                             const unsigned char* const* rowPointers,
	                                             bool mipmap = false);
	/// Frees the texture's resources once the GPU is done with them, see destroyLater()
	void destroyTexture(VulkanTexture&);
	/// Replaces the texture's pixels, and regenerates its mipmaps if it has any. The new ones are
	/// used by all of the current frame's draws, also those that have been recorded already.
	void updateTextureBytes(VulkanTexture&, int width, int height, const unsigned char* rgba);
	/// Gives a texture created without mipmaps a mipmap chain generated from its pixels. Does
	/// nothing if it already has one.
	void enableMipmaps(VulkanTexture&);
	/// Samples the texture with \a minFilter and \a magFilter from now on, see
	/// Sprite::setTextureFilter. Draws recorded earlier in the frame keep the old ones.
	void setTextureFilter(VulkanTexture&, TextureFilter minFilter, TextureFilter magFilter);

	/// Draw a textured primitive (\a xyuv: interleaved x, y, u, v) modulated by \a color.
	void drawSprite(const VulkanTexture&, const float* xyuv, std::size_t vertexCount, PrimitiveType,
	                const Mat3& modelview, Rgba color);
	/// Draw a textured primitive with each of its channels (RGBA) mixed towards \a lerpColor (and
	/// an alpha of 0) by \a lerpFactors, like OpenGL's texture shader does.
	void drawSprite(const VulkanTexture&, const float* xyuv, std::size_t vertexCount, PrimitiveType,
	                const Mat3& modelview, Rgb lerpColor, std::array<float, 4> lerpFactors);

	/// Reads back a \a width x \a height region of the current frame as tightly packed RGB bytes,
	/// bottom row first (matching OpenGL's glReadPixels). Flushes the pending draws first.
	void readPixels(unsigned char* rgb, int x, int y, int width, int height);

	/// "Vulkan" and the device's version, with its driver if it tells, see jngl::getGraphicsApi()
	[[nodiscard]] std::string getGraphicsApi() const;

	/// Creates an off-screen render target (see jngl::FrameBuffer), cleared to transparent.
	/// \param antiAliased Multisampled while anti-aliasing is enabled, if it's supported
	/// \param hdr With 16-bit float channels, see hdrFormat
	std::unique_ptr<VulkanFramebuffer> createFramebuffer(int width, int height, bool antiAliased,
	                                                     bool hdr);

	/// Format of HDR FrameBuffers, which every Vulkan implementation can render into, blend and
	/// sample with linear filtering
	static constexpr VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
	/// Schedules \a framebuffer's resources for destruction once the GPU is done with them.
	void destroyFramebuffer(VulkanFramebuffer&);
	/// Samples the framebuffer with the requested filter, caching both modes without changing
	/// the default or allocating new samplers on each draw.
	const VulkanTexture& framebufferTexture(VulkanFramebuffer&, TextureFilter);

	/// Redirects subsequent draws into \a framebuffer until popRenderTarget() is called. Render
	/// targets nest (FrameBuffers can be used inside one another).
	void pushRenderTarget(VulkanFramebuffer& framebuffer);
	void popRenderTarget();

	/// Clears the render target that's currently bound (the active FrameBuffer, or the screen),
	/// within the scissor, like glClear. Does nothing if no frame has begun.
	void clearCurrentRenderTarget(Rgba color);

	/// Builds a custom shader program (see jngl::ShaderProgram)
	std::unique_ptr<VulkanShaderProgram> createShaderProgram(CompiledProgram);
	/// \overload with SPIR-V compiled by jngl-shaderc
	std::unique_ptr<VulkanShaderProgram> createShaderProgram(const ShaderBytecode&);
	void destroyShaderProgram(VulkanShaderProgram&);
	/// Makes \a program (or nullptr for the built-in sprite shader) the one used by drawSprite.
	void setActiveShaderProgram(const VulkanShaderProgram* program);
	/// Writes \a bytes at \a offset into the active program's UBO (must be bound via use()).
	void setActiveProgramUniform(uint32_t offset, const void* data, uint32_t bytes);

	/// Blending state of everything that's drawn (OpenGL's glEnable/glDisable(GL_BLEND) /
	/// glBlendFunc / glColorMask). Selects among the pipelines' variants; see blendVariant().
	void setBlendingEnabled(bool enabled);
	[[nodiscard]] bool isBlendingEnabled() const;
	/// See BlendVariant
	enum class SpriteBlend : uint8_t {
		Composite,
		Premultiplied,
		AddAlpha,
		Additive,
		PremultipliedAdditive,
		Multiply,
		Screen,
	};
	void setSpriteBlend(SpriteBlend);
	[[nodiscard]] SpriteBlend getSpriteBlend() const;
	void setAlphaOnlyWrite(bool);
	[[nodiscard]] bool isAlphaOnlyWrite() const;

	/// Toggles v-sync by switching the swapchain present mode (FIFO vs mailbox/immediate).
	void setVerticalSync(bool enabled);
	[[nodiscard]] bool getVerticalSync() const;

	/// Whether 4x MSAA is supported for the swapchain and FrameBuffers.
	[[nodiscard]] bool isMultisampleSupported() const;
	void setMultisampleAntiAliasing(bool enabled);
	[[nodiscard]] bool getMultisampleAntiAliasing() const;

	/// Configures letterboxing: black bars outside a centered \a canvasWidth x \a canvasHeight area.
	void updateLetterboxing(int framebufferWidth, int framebufferHeight, int canvasWidth,
	                        int canvasHeight);

	/// Clips drawing to \a box (see jngl::applyScissor), or only to the window's letterboxing
	void setScissor(std::optional<ScissorBox> box);

private:
	void applyScissor(VkCommandBuffer cmd, VkExtent2D extent) const;
	void applyViewport(VkCommandBuffer cmd, VkExtent2D extent) const;
	void clearSwapchainCanvas(const Rgb& color);
	/// What drawing into what's \a extent big is clipped to, see GpuScissor::clip
	[[nodiscard]] VkRect2D effectiveScissor(VkExtent2D extent) const;
	/// The swapchain's extent, or the FrameBuffer's that's drawn on
	[[nodiscard]] VkExtent2D currentRenderTargetExtent() const;
	void queryMsaaSupport();
	[[nodiscard]] bool swapchainMsaaActive() const;
	void createMsaaAttachments();
	void destroyMsaaAttachments();
	void destroyColoredPipelines();
	void destroyTexturedPipelines();
	/// The offscreen render pass that the pipelines of \a kind are built against
	[[nodiscard]] VkRenderPass pipelineRenderPass(PassKind kind) const;
	[[nodiscard]] VkSampleCountFlagBits pipelineSamples(PassKind kind) const;
	/// Builds the built-in pipelines with \a variant for render passes of \a kind, if they
	/// haven't been yet
	void ensurePipelines(PassKind kind, BlendVariant variant);
	/// Builds \a program's pipelines with \a variant for render passes of \a kind, if they haven't
	/// been yet
	void ensureProgramPipelines(const VulkanShaderProgram& program, PassKind kind,
	                            BlendVariant variant);
	void rebuildSwapchainRendering();
	void createInstance();
	void createSurface();
	void pickPhysicalDevice();
	void createLogicalDevice();
	void createSwapchain();
	void createImageViews();
	void createRenderPass();
	void createFramebuffers();
	void createCommandPoolAndBuffers();
	void createSyncObjects();
	/// Creates the per-swapchain-image "render finished" semaphores (recreated with the swapchain).
	void createPresentSemaphores();
	/// Builds the pipelines with \a variant for every topology, see pipelineIndex()
	void buildColoredPipelines(VkShaderModule vert, VkShaderModule frag,
	                           VkRenderPass targetRenderPass, VkSampleCountFlagBits samples,
	                           BlendVariant variant,
	                           std::array<VkPipeline, VulkanShaderProgram::pipelineCount>& out);
	void buildRoundedPipeline(VkShaderModule vert, VkShaderModule frag,
	                          VkRenderPass targetRenderPass, VkSampleCountFlagBits samples,
	                          BlendVariant variant, VkPipeline& out);
	void destroyRoundedPipelines();
	void createVertexBuffers();
	[[nodiscard]] DynamicVertexBuffer createVertexBuffer(VkDeviceSize capacity);
	void destroyVertexBuffer(DynamicVertexBuffer&);
	/// Copies \a bytes of vertex data into the current frame's vertex buffer, growing it if it's
	/// full, and returns the buffer and offset to bind
	std::pair<VkBuffer, VkDeviceSize> uploadVertices(const void* data, VkDeviceSize bytes);
	void createUniformBuffers();
	[[nodiscard]] DynamicUniformBuffer createUniformBuffer(VkDeviceSize capacity);
	void destroyUniformBuffer(DynamicUniformBuffer&);
	/// Creates pipelineLayout, which all pipelines use
	void createPipelineLayout();
	/// Builds textured pipelines with \a variant for every topology from the given shader modules,
	/// see pipelineIndex()
	void buildTexturedPipelines(VkShaderModule vert, VkShaderModule frag,
	                            VkRenderPass targetRenderPass, VkSampleCountFlagBits samples,
	                            BlendVariant variant,
	                            std::array<VkPipeline, VulkanShaderProgram::pipelineCount>& out);
	/// The one for the current blend state
	[[nodiscard]] BlendVariant blendVariant() const;
	/// Index into coloredPipelines, texturedPipelines and VulkanShaderProgram::pipelines
	[[nodiscard]] static size_t pipelineIndex(BlendVariant, PrimitiveType);
	/// Adds a pool to descriptorPools
	void createDescriptorPool();
	/// Allocates a descriptor set with \a layout (texturedSetLayout or uniformsSetLayout) from the
	/// first of descriptorPools that has room, or a new one, and returns it with the pool it's
	/// from, see freeDescriptorSet()
	[[nodiscard]] std::pair<VkDescriptorSet, VkDescriptorPool>
	allocateDescriptorSet(VkDescriptorSetLayout layout);
	void freeDescriptorSet(VkDescriptorSet, VkDescriptorPool, VkDescriptorSetLayout layout);
	/// Makes \a data the uniforms of the next draws: pushes them, or copies them into this frame's
	/// ring and binds them (dynamic offset). Also binds \a textureSet, if it isn't VK_NULL_HANDLE.
	void bindUniforms(VkCommandBuffer cmd, const UniformBlock& block,
	                  const std::vector<uint8_t>& data,
	                  VkDescriptorSet textureSet = VK_NULL_HANDLE);
	/// Creates offscreenRenderPasses. Pipelines are built against these, as they don't change.
	void createOffscreenRenderPasses();
	/// Records a render pass that copies \a framebuffer's color into all samples of its msaaImage
	void expandIntoSamples(VulkanFramebuffer& framebuffer);
	/// Resolves what's been drawn into the multisampled image of \a framebuffer into its color
	/// image, outside of any render pass
	void resolveFramebuffer(VulkanFramebuffer& framebuffer);

	/// Requests a render pass for the current target. Drawing starts it lazily so that an initial
	/// clear can replace LOAD and empty LOAD passes can be skipped.
	void beginCurrentRenderPass(VkAttachmentLoadOp loadOp);
	/// Starts a deferred render pass when a draw actually needs it.
	void ensureRenderPass();
	/// Ends an active pass, or records a pending clear without drawing anything.
	/// Returns whether it resolved the swapchain, so a separate resolve pass can be skipped.
	bool endCurrentRenderPass(bool resolve = false);
	/// With MSAA, resolves what's been drawn into the swapchain image so far, outside of any render
	/// pass. Its layout is PRESENT_SRC_KHR afterwards.
	void resolveSwapchain();
	/// Sets up the texture's combined-image-sampler descriptor set, sampling its view with its
	/// sampler
	void allocateTextureDescriptor(VulkanTexture&);
	/// Immediately destroys a framebuffer's GPU resources (assumes the GPU is no longer using them).
	void freeFramebufferResources(VulkanFramebuffer&);
	/// Immediately destroys a texture's GPU resources (assumes the GPU is no longer using them).
	void freeTextureResources(const VulkanTexture&);
	/// Calls \a destroy once the GPU is done with what might be referenced by the current or an
	/// in-flight frame's command buffer, see endFrame()
	void destroyLater(std::function<void()> destroy);
	/// Creates an RGBA image with \a mipLevels levels which can be sampled and blitted from/to
	void createTextureImage(VulkanTexture&, uint32_t mipLevels);
	/// Creates the view, sampler and descriptor set for the texture's image
	void createTextureDescriptor(VulkanTexture&);
	/// Creates the texture's sampler from its minFilter and magFilter
	void createTextureSampler(VulkanTexture&);
	/// Records blits that fill all of the texture's mip levels from the first one, which has to be
	/// in TRANSFER_DST_OPTIMAL like the others. Leaves all of them in SHADER_READ_ONLY_OPTIMAL.
	static void recordMipmapGeneration(VkCommandBuffer, const VulkanTexture&);

	void cleanupSwapchain();
	void recreateSwapchain();
	[[nodiscard]] VkPresentModeKHR choosePresentMode() const;

	[[nodiscard]] uint32_t findMemoryType(uint32_t typeFilter,
	                                      VkMemoryPropertyFlags properties) const;

	/// Records and submits \a record on a transient command buffer, waiting for completion.
	void submitOneTime(const std::function<void(VkCommandBuffer)>& record);
	/// Records \a record into the upload command buffer, which is submitted ahead of the frame's,
	/// so that the uploads are done before any of its draws, without waiting for them now
	void recordUpload(const std::function<void(VkCommandBuffer)>& record);
	/// Keeps \a buffer and \a memory until the uploads that copy from them are done
	void keepStagingBuffer(VkBuffer buffer, VkDeviceMemory memory);
	/// The command buffers to submit for the current frame: the pending uploads first, if there
	/// are any
	std::vector<VkCommandBuffer> withPendingUploads(VkCommandBuffer frameCommands);
	/// Ends the current frame's command buffer and submits it after the pending uploads, without
	/// presenting it. \a fence is signaled once the GPU is done.
	void submitWithoutPresenting(VkFence fence);

	/// Maximum number of frames the CPU may be working on ahead of the GPU.
	static constexpr uint32_t maxFramesInFlight = 2;

#ifdef __ANDROID__
	ANativeWindow* window; ///< nullptr after releaseWindow()
	/// Whether releaseWindow() has discarded a frame that setWindow() has to begin again
	bool frameDiscarded = false;
#else
	SDL_Window* window; ///< nullptr after releaseWindow()
#endif

	VkInstance instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
	VkSurfaceKHR surface = VK_NULL_HANDLE;

	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
	uint32_t graphicsQueueFamily = 0;
	uint32_t presentQueueFamily = 0;
	VkDevice device = VK_NULL_HANDLE;
	VkQueue graphicsQueue = VK_NULL_HANDLE;
	VkQueue presentQueue = VK_NULL_HANDLE;

	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	VkFormat swapchainImageFormat = VK_FORMAT_UNDEFINED;
	VkExtent2D swapchainExtent{};
	std::vector<VkImage> swapchainImages;
	std::vector<VkImageView> swapchainImageViews;
	// For renderPass, loadRenderPass and resolveRenderPass: with MSAA, the multisampled image and
	// the swapchain image it's resolved into
	std::vector<VkFramebuffer> swapchainFramebuffers;
	struct MsaaColorAttachment {
		VkImage image = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		VkImageView view = VK_NULL_HANDLE;
	};
	std::vector<MsaaColorAttachment> msaaColorAttachments;

	VkRenderPass renderPass = VK_NULL_HANDLE;
	// Same as renderPass but with a LOAD (instead of CLEAR) load operation, used to resume a frame
	// after readPixels has flushed it mid-way or a FrameBuffer has been drawn into. With MSAA, it
	// continues drawing into the multisampled image.
	VkRenderPass loadRenderPass = VK_NULL_HANDLE;
	// MSAA variants that resolve into the swapchain image in the final drawing pass. Also used
	// without draws when no drawing pass is active, e.g. by readPixels (see resolveSwapchain).
	VkRenderPass resolveRenderPass = VK_NULL_HANDLE;
	VkRenderPass clearResolveRenderPass = VK_NULL_HANDLE;
	// Render passes used when drawing into a FrameBuffer, for each of its formats: the swapchain's
	// (so that the pipelines built against them work with the swapchain's render passes, too) and
	// hdrFormat. Indexed by VulkanFramebuffer::hdr.
	struct OffscreenRenderPasses {
		// LOAD, or CLEAR when the first operation replaces the entire attachment
		VkRenderPass single = VK_NULL_HANDLE;
		VkRenderPass singleClear = VK_NULL_HANDLE;
		// Same for an anti-aliased FrameBuffer: draws into its multisampled image (LOAD), leaving
		// its color image alone. If MSAA is supported.
		VkRenderPass msaa = VK_NULL_HANDLE;
		VkRenderPass msaaClear = VK_NULL_HANDLE;
		// Resolve into color in the last drawing pass, or without draws (see resolveFramebuffer).
		VkRenderPass resolve = VK_NULL_HANDLE;
		VkRenderPass resolveClear = VK_NULL_HANDLE;
		// Only the multisampled image of an anti-aliased FrameBuffer, see expandIntoSamples
		VkRenderPass expand = VK_NULL_HANDLE;
	};
	std::array<OffscreenRenderPasses, 2> offscreenRenderPasses{};
	void createOffscreenRenderPasses(VkFormat, OffscreenRenderPasses&);
	// Stack of active FrameBuffers; empty means drawing targets the swapchain.
	std::vector<VulkanFramebuffer*> renderTargetStack;
	bool renderPassActive = false;
	VkAttachmentLoadOp pendingLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	Rgba pendingClearColor{ 0.f, 0.f, 0.f, 0.f };
	// Record MSAA draws separately so that finishing a target can resolve in its drawing pass,
	// while an interruption by a nested target only stores the samples for later drawing.
	VkCommandBuffer renderCommands = VK_NULL_HANDLE;
	VkRenderPassBeginInfo deferredPass{};
	VkClearValue deferredClear{};
	std::array<std::vector<VkCommandBuffer>, maxFramesInFlight> secondaryCommands;
	std::array<size_t, maxFramesInFlight> usedSecondaryCommands{};
	// Reused when expanding larger triangle fans, avoiding Metal's GPU topology emulation.
	std::vector<float> triangulatedVertices;
	// What's been destroyed while it might still be referenced by an in-flight (or not yet
	// submitted) command buffer, e.g. textures and FrameBuffers, which is actually freed once
	// enough frames have passed, see destroyLater() and endFrame()
	struct PendingDestruction {
		std::function<void()> destroy;
		int framesUntilFree;
	};
	std::vector<PendingDestruction> pendingDestructions;
	VkCommandPool commandPool = VK_NULL_HANDLE;
	std::vector<VkCommandBuffer> commandBuffers;
	// Per frame in flight, see recordUpload(). Submitted with the frame's command buffer, or before
	// it's flushed by readPixels.
	std::vector<VkCommandBuffer> uploadCommandBuffers;
	// Whether uploadCommandBuffers[currentFrame] is being recorded and hasn't been submitted yet
	bool uploadPending = false;
	struct StagingBuffer {
		VkBuffer buffer;
		VkDeviceMemory memory;
	};
	// Copied from by the pending uploads
	std::vector<StagingBuffer> pendingStagingBuffers;
	// Per frame in flight: copied from by the uploads submitted with it, so they're freed once its
	// fence has signaled
	std::vector<std::vector<StagingBuffer>> retiredStagingBuffers;

	std::vector<VkSemaphore> imageAvailableSemaphores;
	std::vector<VkSemaphore> renderFinishedSemaphores;
	std::vector<VkFence> inFlightFences;
	VkFence readbackFence = VK_NULL_HANDLE; // signalled by the readPixels flush submit

	// The layout of all pipelines: set 0 = combined image sampler; set 1 = the UBO of uniforms
	// that don't fit into the push constants, see ShaderCompiler.hpp
	VkDescriptorSetLayout texturedSetLayout = VK_NULL_HANDLE;
	VkDescriptorSetLayout uniformsSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;

	// The uniforms of the built-in shaders, see BuiltinShaders.hpp
	UniformBlock coloredUniforms;
	UniformBlock roundedUniforms;
	UniformBlock texturedUniforms;
	// Reused for writing each draw's uniforms, see prepareDrawUniforms()
	std::vector<uint8_t> drawUniforms;

	// Pipelines drawing single-color geometry with the built-in "simple" shader. There's one per
	// blend variant and primitive topology; they share the shader modules. Indexed by PassKind and
	// pipelineIndex(), built by ensurePipelines().
	std::array<std::array<VkPipeline, VulkanShaderProgram::pipelineCount>, passKindCount>
	    coloredPipelines{};

	// Indexed by PassKind and BlendVariant
	std::array<std::array<VkPipeline, blendVariantCount>, passKindCount> roundedPipelines{};

	// Pipeline drawing textured geometry (sprites, text) with the built-in texture shader. Indexed
	// by PassKind and pipelineIndex().
	std::array<std::array<VkPipeline, VulkanShaderProgram::pipelineCount>, passKindCount>
	    texturedPipelines{};
	// Each holds the descriptor sets of up to descriptorPoolTextures textures and
	// descriptorPoolUniformBuffers uniform buffers. Another one's added when they're all full.
	// What's allocated from them is counted, as not every driver reports when a pool is full
	// (lavapipe doesn't).
	struct DescriptorPool {
		VkDescriptorPool pool;
		uint32_t textures = 0;
		uint32_t uniformBuffers = 0;
	};
	std::vector<DescriptorPool> descriptorPools;
	static constexpr uint32_t descriptorPoolTextures = 1024;
	static constexpr uint32_t descriptorPoolUniformBuffers = 16;
	// Custom shader program currently bound via ShaderProgram::use(); nullptr = built-in shader.
	const VulkanShaderProgram* activeShaderProgram = nullptr;
	bool blendingEnabled = true;
	SpriteBlend spriteBlend = SpriteBlend::Composite;
	bool alphaOnlyWrite = false;

	// Host-visible vertex buffer per frame in flight, written directly each frame. `used` is reset
	// in beginFrame and grows as the draw calls append geometry, see uploadVertices.
	std::vector<DynamicVertexBuffer> vertexBuffers;
	// Buffers that ran full during a frame and were replaced by a bigger one. They're still
	// referenced by that frame's command buffer, so they're destroyed once its fence has signaled.
	std::vector<std::vector<DynamicVertexBuffer>> retiredVertexBuffers;

	// Per-frame dynamic UBO ring: each drawSprite with custom uniforms snapshots staging into here
	// so mid-frame setUniform updates don't overwrite earlier draws still pending on the GPU. Grows
	// like vertexBuffers, see bindUniforms.
	std::vector<DynamicUniformBuffer> uniformBuffers;
	std::vector<std::vector<DynamicUniformBuffer>> retiredUniformBuffers;
	VkDeviceSize minUniformBufferOffsetAlignment = 256;
	// Max UBO size we bind per draw: the maxUniformBufferRange that every device supports
	static constexpr VkDeviceSize uniformDynamicRange = 16384;

	uint32_t currentFrame = 0;
	uint32_t currentImageIndex = 0;
	bool frameActive = false;
	// The swapchain has to be recreated after the current frame has been presented, e.g. as the
	// window has been resized or v-sync toggled
	bool swapchainRecreatePending = false;
	// Set once the current frame's imageAvailable semaphore has been waited on (by a readPixels
	// flush), so endFrame doesn't wait on it a second time.
	bool imageAvailableWaited = false;

	bool validationEnabled = false;
	bool verticalSyncEnabled = true;
	bool msaaSupported = false;
	bool msaaEnabled = true;
	bool msaaRebuildPending = false;
	bool pendingMsaaEnabled = true;
	VkSampleCountFlagBits msaaSampleCount = VK_SAMPLE_COUNT_1_BIT;
	// What the active render pass (the swapchain's or a FrameBuffer's) draws into, which decides
	// the pipelines that have to be used
	PassKind currentPassKind = PassKind::Ldr;

	GpuScissor scissor;

	Mat4 projection;
	Rgb currentClearColor{ 0, 0, 0 }; // swapchain clear color for the current frame
};

} // namespace jngl
