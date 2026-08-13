#include "skytri/camera_controller.h"

#include <glm/gtc/matrix_transform.hpp>

namespace skytri {

CameraController::CameraController(int width, int height, float fov)
    : camera_(glm::vec3(0.0f, 0.0f, 3.0f)),
      width_(width),
      height_(height),
      fov_(fov),
      lastX_(width / 2.0f),
      lastY_(height / 2.0f)
{
}

void CameraController::attachToWindow(GLFWwindow* window)
{
    window_ = window;
    glfwSetWindowUserPointer(window, this);
    prevCursorPosCallback_ = glfwSetCursorPosCallback(window, CameraController::glfwMouseCallback);
    prevScrollCallback_ = glfwSetScrollCallback(window, CameraController::glfwScrollCallback);
    prevFramebufferSizeCallback_ = glfwSetFramebufferSizeCallback(window, CameraController::glfwFramebufferSizeCallback);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    glViewport(0, 0, width_, height_);
}

void CameraController::setViewport(int width, int height)
{
    width_ = width;
    height_ = height;
    glViewport(0, 0, width_, height_);
}

void CameraController::processInput(GLFWwindow* window, float deltaTime)
{
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, true);

    static bool tabWas = false;
    bool tabIs = glfwGetKey(window, GLFW_KEY_TAB) == GLFW_PRESS;
    if (tabIs && !tabWas)
        toggleMouseCapture(window);
    tabWas = tabIs;

    static bool cWas = false;
    bool cIs = glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS;
    if (cIs && !cWas)
        setOrbitMode(!orbitMode_);
    cWas = cIs;

    if (!imguiCaptureMouse_ && !orbitMode_)
    {
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
            camera_.ProcessKeyboard(FORWARD, deltaTime);
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
            camera_.ProcessKeyboard(BACKWARD, deltaTime);
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
            camera_.ProcessKeyboard(LEFT, deltaTime);
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
            camera_.ProcessKeyboard(RIGHT, deltaTime);
    }
}

void CameraController::onMouseMove(double xpos, double ypos)
{
    if (imguiCaptureMouse_)
        return;

    float x = static_cast<float>(xpos);
    float y = static_cast<float>(ypos);

    if (firstMouse_)
    {
        lastX_ = x;
        lastY_ = y;
        firstMouse_ = false;
    }

    float xOffset = x - lastX_;
    float yOffset = lastY_ - y;
    lastX_ = x;
    lastY_ = y;

    if (orbitMode_)
    {
        camYaw_ += xOffset * CAM_SENSITIVITY;
        camPitch_ += yOffset * CAM_SENSITIVITY;
        camPitch_ = glm::clamp(camPitch_, CAM_MIN_PITCH, CAM_MAX_PITCH);
    }
    else
    {
        camera_.ProcessMouseMovement(xOffset, yOffset);
    }
}

void CameraController::onScroll(double yoffset)
{
    if (imguiCaptureMouse_)
        return;

    if (orbitMode_)
    {
        camDistance_ -= static_cast<float>(yoffset) * 0.3f;
        camDistance_ = glm::clamp(camDistance_, CAM_MIN_DIST, CAM_MAX_DIST);
    }
    else
    {
        camera_.ProcessMouseScroll(static_cast<float>(yoffset));
    }
}

glm::mat4 CameraController::getViewMatrix(const glm::vec3& orbitTarget) const
{
    if (orbitMode_)
        return makeOrbitView(camYaw_, camPitch_, camDistance_, orbitTarget);
    return camera_.GetViewMatrix();
}

glm::mat4 CameraController::getProjectionMatrix() const
{
    return glm::perspective(glm::radians(fov_),
                            static_cast<float>(width_) / height_,
                            0.1f,
                            100.0f);
}

bool CameraController::isOrbitMode() const
{
    return orbitMode_;
}

void CameraController::setOrbitMode(bool enabled)
{
    orbitMode_ = enabled;
    firstMouse_ = true;
}

bool CameraController::isMouseCaptured() const
{
    return imguiCaptureMouse_;
}

void CameraController::toggleMouseCapture(GLFWwindow* window)
{
    imguiCaptureMouse_ = !imguiCaptureMouse_;
    glfwSetInputMode(window, GLFW_CURSOR,
                     imguiCaptureMouse_ ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    firstMouse_ = true;
}

float CameraController::getOrbitYaw() const { return camYaw_; }
float CameraController::getOrbitPitch() const { return camPitch_; }
float CameraController::getOrbitDistance() const { return camDistance_; }
float CameraController::getOrbitTargetHeight() const { return camTargetHeight_; }

void CameraController::setOrbitYaw(float yaw) { camYaw_ = yaw; }
void CameraController::setOrbitPitch(float pitch) { camPitch_ = glm::clamp(pitch, CAM_MIN_PITCH, CAM_MAX_PITCH); }
void CameraController::setOrbitDistance(float distance) { camDistance_ = glm::clamp(distance, CAM_MIN_DIST, CAM_MAX_DIST); }
void CameraController::setOrbitTargetHeight(float height) { camTargetHeight_ = height; }

void CameraController::glfwMouseCallback(GLFWwindow* window, double xpos, double ypos)
{
    auto* self = static_cast<CameraController*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->onMouseMove(xpos, ypos);
        if (self->prevCursorPosCallback_)
            self->prevCursorPosCallback_(window, xpos, ypos);
    }
}

void CameraController::glfwScrollCallback(GLFWwindow* window, double xoffset, double yoffset)
{
    auto* self = static_cast<CameraController*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->onScroll(yoffset);
        if (self->prevScrollCallback_)
            self->prevScrollCallback_(window, xoffset, yoffset);
    }
}

void CameraController::glfwFramebufferSizeCallback(GLFWwindow* window, int width, int height)
{
    auto* self = static_cast<CameraController*>(glfwGetWindowUserPointer(window));
    if (self)
    {
        self->setViewport(width, height);
        if (self->prevFramebufferSizeCallback_)
            self->prevFramebufferSizeCallback_(window, width, height);
    }
}

glm::mat4 CameraController::makeOrbitView(float yaw, float pitch, float distance, const glm::vec3& target)
{
    float yawRad = glm::radians(yaw);
    float pitchRad = glm::radians(pitch);
    glm::vec3 camPos = target + glm::vec3(
        distance * cos(pitchRad) * sin(yawRad),
        distance * sin(pitchRad),
        distance * cos(pitchRad) * cos(yawRad)
    );
    return glm::lookAt(camPos, target, glm::vec3(0.0f, 1.0f, 0.0f));
}

} // namespace skytri
