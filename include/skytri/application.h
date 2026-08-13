#pragma once

#include <glad/glad.h>
#include <GLFW/glfw3.h>

// skytri::application provides common initialization helpers for the main
// application, including window creation, GLAD setup, ImGui integration, and
// framebuffers / fullscreen quad setup.
namespace skytri {

// Create an OpenGL window using GLFW and return the window pointer.
GLFWwindow* initWindow(int width, int height, const char* title);

// Initialize GLAD after the OpenGL context is current.
bool initGlad();

// Initialize ImGui for the given GLFW window.
void setupImGui(GLFWwindow* window);

// Shutdown ImGui and release its resources.
void shutdownImGui();

// Create an offscreen framebuffer with a color texture and depth texture.
void createFramebuffer(int width, int height,
                       unsigned int& fbo,
                       unsigned int& colorTex,
                       unsigned int& depthTex);

// Create a fullscreen quad VAO/VBO used for post-processing.
void createFullscreenQuad(unsigned int& quadVAO, unsigned int& quadVBO);

} // namespace skytri
