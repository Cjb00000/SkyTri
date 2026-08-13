#pragma once

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include <skytri/camera.h>

namespace skytri {

// CameraController encapsulates free and orbit camera behavior, input handling,
// and viewport/projection setup for the SkyTri application.
class CameraController {
public:
    CameraController(int width, int height, float fov = 60.0f);

    void attachToWindow(GLFWwindow* window);
    void setViewport(int width, int height);

    void processInput(GLFWwindow* window, float deltaTime);
    void onMouseMove(double xpos, double ypos);
    void onScroll(double yoffset);

    glm::mat4 getViewMatrix(const glm::vec3& orbitTarget) const;
    glm::mat4 getProjectionMatrix() const;

    bool isOrbitMode() const;
    void setOrbitMode(bool enabled);

    bool isMouseCaptured() const;
    void toggleMouseCapture(GLFWwindow* window);

    float getOrbitYaw() const;
    float getOrbitPitch() const;
    float getOrbitDistance() const;
    float getOrbitTargetHeight() const;

    void setOrbitYaw(float yaw);
    void setOrbitPitch(float pitch);
    void setOrbitDistance(float distance);
    void setOrbitTargetHeight(float height);

private:
    static void glfwMouseCallback(GLFWwindow* window, double xpos, double ypos);
    static void glfwScrollCallback(GLFWwindow* window, double xoffset, double yoffset);
    static void glfwFramebufferSizeCallback(GLFWwindow* window, int width, int height);

    static glm::mat4 makeOrbitView(float yaw, float pitch, float distance, const glm::vec3& target);

    GLFWwindow* window_ = nullptr;
    GLFWcursorposfun prevCursorPosCallback_ = nullptr;
    GLFWscrollfun prevScrollCallback_ = nullptr;
    GLFWframebuffersizefun prevFramebufferSizeCallback_ = nullptr;
    Camera camera_;
    int width_;
    int height_;
    float fov_;
    bool orbitMode_ = false;
    bool imguiCaptureMouse_ = false;
    bool firstMouse_ = true;
    float lastX_;
    float lastY_;
    float camYaw_ = 0.0f;
    float camPitch_ = 20.0f;
    float camDistance_ = 3.0f;
    float camTargetHeight_ = 0.8f;

    static constexpr float CAM_SENSITIVITY = 0.15f;
    static constexpr float CAM_MIN_PITCH = 3.0f;
    static constexpr float CAM_MAX_PITCH = 85.0f;
    static constexpr float CAM_MIN_DIST = 0.5f;
    static constexpr float CAM_MAX_DIST = 15.0f;
};

} // namespace skytri
